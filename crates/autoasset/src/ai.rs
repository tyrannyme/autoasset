//! The built-in AI runner: describes packs (first) and assets with the user's own API key.
//!
//! Results go into the annotation layer as `ai` notes, which the user can edit or revert.
//! Providers: Anthropic (through the official SDK), OpenAI and OpenRouter (their chat
//! completions HTTP API). Nothing here runs unless the user starts it with a key.

use anyhow::{Context, Result, anyhow, bail};
use autoasset_core::{db, ids, notes, query, thumbs};
use base64::Engine;
use clap::Args;
use rusqlite::{Connection, OptionalExtension};
use serde::Deserialize;
use serde_json::{Value, json};
use std::path::{Path, PathBuf};
use std::sync::Arc;

#[derive(Args, Clone)]
pub struct AiArgs {
    /// anthropic, openai or openrouter (default: the first whose key is set).
    #[arg(long)]
    provider: Option<String>,
    /// Model id. Default: Opus 5.5 for packs and Haiku 5.5 for assets (anthropic, openrouter),
    /// gpt-6.3-astra for packs and gpt-6-luna for assets (openai).
    #[arg(long)]
    model: Option<String>,
    /// What to describe: packs (default) or assets.
    #[arg(long, default_value = "packs")]
    scope: String,
    /// Only assets in this pack (with --scope assets).
    #[arg(long)]
    pack: Option<String>,
    /// How many items to describe in this run.
    #[arg(long, default_value_t = 20)]
    limit: usize,
    /// Requests in flight at once.
    #[arg(long, default_value_t = 4)]
    concurrency: usize,
    /// Print the first request's prompt and image size, and send nothing.
    #[arg(long)]
    dry_run: bool,
}

#[derive(Deserialize, Debug)]
struct Answer {
    description: String,
    #[serde(default)]
    tags: Vec<String>,
    #[serde(default)]
    license: String,
}

const SYSTEM: &str = "You catalog game assets that a game developer owns, so they and their coding agents can find \
them later. Describe only what the evidence shows: the picture, file names, measured facts and the pack's own \
documents. Write plain, specific prose: what it is, the visual or sonic style, and what kind of game or scene it \
suits. No marketing language. Tags are short lowercase search words (subject, style, genre, use). For license, \
name the license only when a license or readme text states it; otherwise return an empty string.";

fn schema() -> Value {
    json!({
        "type": "object",
        "properties": {
            "description": { "type": "string", "description": "2-4 sentences." },
            "tags": { "type": "array", "items": { "type": "string" }, "description": "5-15 tags." },
            "license": { "type": "string", "description": "License name or empty string." }
        },
        "required": ["description", "tags", "license"],
        "additionalProperties": false
    })
}

struct Job {
    id: String,
    prompt: String,
    image: Option<Vec<u8>>,
}

/// The model used when `--model` isn't given: a large model for packs (a few thousand
/// requests, where quality matters most) and a small, cheap vision model for assets (up to
/// hundreds of thousands). See docs/decisions.md.
fn default_model(provider: &str, scope: &str) -> Option<&'static str> {
    let assets = scope == "assets";
    Some(match (provider, assets) {
        ("anthropic", false) => "claude-opus-5-5",
        ("anthropic", true) => "claude-haiku-5-5",
        ("openai", false) => "gpt-6.3-astra",
        ("openai", true) => "gpt-6-luna",
        ("openrouter", false) => "anthropic/claude-opus-5.5",
        ("openrouter", true) => "anthropic/claude-haiku-5.5",
        _ => return None,
    })
}

pub fn run(home: PathBuf, a: AiArgs, json_out: bool) -> Result<()> {
    let provider = match a.provider.clone() {
        Some(p) => p,
        None => ["anthropic", "openrouter", "openai"]
            .iter()
            .find(|p| std::env::var(key_var(p)).is_ok())
            .map(|s| s.to_string())
            .unwrap_or_else(|| "anthropic".into()),
    };
    let model = match &a.model {
        Some(m) => m.clone(),
        None => match default_model(&provider, &a.scope) {
            Some(m) => m.into(),
            None => bail!("unknown provider {provider}: use anthropic, openai or openrouter"),
        },
    };
    let c = db::open_catalog(&home, 8192)?;
    let th = db::open_thumbs(&home, 4096)?;
    let jobs = match a.scope.as_str() {
        "packs" => pack_jobs(&c, &th, a.limit)?,
        "assets" => asset_jobs(&c, &th, a.limit, a.pack.as_deref())?,
        s => bail!("scope must be packs or assets, not {s}"),
    };
    drop(c);
    if jobs.is_empty() {
        println!(
            "{}",
            json!({ "described": 0, "note": "nothing left to describe" })
        );
        return Ok(());
    }
    if a.dry_run {
        let j = &jobs[0];
        println!(
            "{}",
            json!({ "provider": provider, "model": model, "items": jobs.len(), "first": { "id": j.id, "prompt": j.prompt, "image_bytes": j.image.as_ref().map(|i| i.len()) } })
        );
        return Ok(());
    }
    let key = std::env::var(key_var(&provider))
        .with_context(|| format!("set {} to use {provider}", key_var(&provider)))?;
    let author = format!("{provider}/{model}");
    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(2)
        .enable_all()
        .build()?;
    let results = rt.block_on(async {
        let sem = Arc::new(tokio::sync::Semaphore::new(a.concurrency.max(1)));
        let anthropic = if provider == "anthropic" {
            Some(anthropic::Client::new(key.clone())?)
        } else {
            None
        };
        let mut tasks = Vec::new();
        for j in jobs {
            let sem = sem.clone();
            let (provider, model, key, client) = (
                provider.clone(),
                model.clone(),
                key.clone(),
                anthropic.clone(),
            );
            tasks.push(tokio::spawn(async move {
                let _permit = sem.acquire_owned().await;
                let r = match client {
                    Some(cl) => call_anthropic(&cl, &model, &j).await,
                    None => {
                        let j2 = (j.prompt.clone(), j.image.clone());
                        tokio::task::spawn_blocking(move || {
                            call_openai_compatible(&provider, &model, &key, &j2.0, j2.1.as_deref())
                        })
                        .await
                        .map_err(|e| anyhow!(e.to_string()))?
                    }
                };
                anyhow::Ok((j.id, r))
            }));
        }
        let mut out = Vec::new();
        for t in tasks {
            out.push(t.await.map_err(|e| anyhow!(e.to_string()))??);
        }
        anyhow::Ok(out)
    })?;
    let mut c = db::open_catalog(&home, 2048)?;
    let (mut ok, mut failed) = (0, Vec::new());
    for (id, r) in results {
        match r {
            Ok(ans) => {
                notes::annotate(
                    &mut c,
                    &id,
                    "description",
                    &ans.description,
                    "ai",
                    Some(&author),
                )?;
                if !ans.tags.is_empty() {
                    notes::annotate(
                        &mut c,
                        &id,
                        "tags",
                        &serde_json::to_string(&ans.tags)?,
                        "ai",
                        Some(&author),
                    )?;
                }
                if !ans.license.trim().is_empty() {
                    notes::annotate(&mut c, &id, "license", &ans.license, "ai", Some(&author))?;
                }
                ok += 1;
                if !json_out {
                    println!("{id}  {}", ans.description);
                }
            }
            Err(e) => failed.push(json!({ "id": id, "error": format!("{e:#}") })),
        }
    }
    let summary = json!({ "described": ok, "failed": failed, "author": author });
    if json_out {
        println!("{summary}");
    } else {
        println!("Described {ok}; {} failed.", failed.len());
    }
    Ok(())
}

fn key_var(provider: &str) -> &'static str {
    match provider {
        "openai" => "OPENAI_API_KEY",
        "openrouter" => "OPENROUTER_API_KEY",
        _ => "ANTHROPIC_API_KEY",
    }
}

fn trim(s: &str, n: usize) -> String {
    if s.len() <= n {
        return s.to_string();
    }
    let mut e = n;
    while !s.is_char_boundary(e) {
        e -= 1;
    }
    format!("{}…", &s[..e])
}

/// Packs without a description, biggest first.
fn pack_jobs(c: &Connection, th: &Connection, limit: usize) -> Result<Vec<Job>> {
    let q = query::PackQuery {
        missing: Some("description".into()),
        sort: Some("assets".into()),
        limit: Some(limit as i64),
        ..Default::default()
    };
    let packs = query::packs(c, &q)?;
    let mut jobs = Vec::new();
    for p in packs["items"].as_array().into_iter().flatten() {
        let id = p["id"].as_str().unwrap_or_default().to_string();
        let Some(detail) = query::pack(c, &id)? else {
            continue;
        };
        let mut names: Vec<String> = Vec::new();
        let mut st = c.prepare_cached(
            "SELECT kind, name, formats FROM assets WHERE pack_id = ?1 ORDER BY sort LIMIT 80",
        )?;
        for r in st.query_map([&id], |r| {
            Ok(format!(
                "{} ({}, {})",
                r.get::<_, String>(1)?,
                r.get::<_, String>(0)?,
                r.get::<_, String>(2)?
            ))
        })? {
            names.push(r?);
        }
        let readme = readme_text(c, &id)?;
        let lic = &detail["license_detail"];
        let prompt = format!(
            "Describe this asset pack.\n\nPack: {}\nFolder in the library: {}\nContents: {}\nLicense found by file scan: {} (file: {})\nLicense text excerpt: {}\nReadme excerpt: {}\nAsset names (sample): {}\n\nThe image is a contact sheet: the pack's preview (if it has one) and thumbnails of sample assets.",
            p["name"].as_str().unwrap_or(""),
            // The path inside the library folder only: where the library lives stays private.
            detail["locations"][0]["folder"].as_str().unwrap_or(""),
            p["counts"],
            lic["detected"].as_str().unwrap_or("none"),
            lic["file"].as_str().unwrap_or("none"),
            trim(lic["excerpt"].as_str().unwrap_or(""), 600),
            trim(&readme, 1500),
            names.join("; ")
        );
        let mut hashes: Vec<Vec<u8>> = Vec::new();
        if let Some(h) = p["preview"].as_str().and_then(ids::from_hex) {
            hashes.push(h.to_vec());
        }
        for s in detail["sample_assets"].as_array().into_iter().flatten() {
            if let Some(h) = s["thumb"].as_str().and_then(ids::from_hex) {
                hashes.push(h.to_vec());
            }
        }
        jobs.push(Job {
            id,
            prompt,
            image: contact_sheet(th, &hashes)?,
        });
    }
    Ok(jobs)
}

fn readme_text(c: &Connection, pack: &str) -> Result<String> {
    let row: Option<(String, String)> = c
        .query_row(
            "SELECT s.path, f.path FROM packs p JOIN files f ON f.pack_id = p.id AND f.path = p.readme_file JOIN sources s ON s.id = f.source_id WHERE p.id = ?1",
            [pack],
            |r| Ok((r.get(0)?, r.get(1)?)),
        )
        .optional()?;
    let Some((root, path)) = row else {
        return Ok(String::new());
    };
    let ext = autoasset_core::classify::ext_of(&path);
    let bytes = autoasset_core::read::read(Path::new(&root), &path).unwrap_or_default();
    Ok(autoasset_core::license::plain_text(
        &bytes[..bytes.len().min(64 * 1024)],
        &ext,
    ))
}

/// Assets without a description, in pack order.
fn asset_jobs(
    c: &Connection,
    th: &Connection,
    limit: usize,
    pack: Option<&str>,
) -> Result<Vec<Job>> {
    let q = query::AssetQuery {
        missing: Some("description".into()),
        pack: pack.map(String::from),
        limit: Some(limit as i64),
        ..Default::default()
    };
    let r = query::assets(c, &q)?;
    let mut jobs = Vec::new();
    for a in r["items"].as_array().into_iter().flatten() {
        let id = a["id"].as_str().unwrap_or_default().to_string();
        let pid = a["pack"]["id"].as_str().unwrap_or_default();
        let pack_desc: Option<String> = c
            .query_row(
                "SELECT value FROM notes WHERE target = ?1 AND field = 'description' AND reverted_at IS NULL ORDER BY id DESC LIMIT 1",
                [format!("p:{pid}")],
                |r| r.get(0),
            )
            .optional()?;
        let mut facts = a.clone();
        if let Some(o) = facts.as_object_mut() {
            for k in ["id", "thumb", "added_at", "copies", "pack"] {
                o.remove(k);
            }
        }
        let prompt = format!(
            "Describe this single game asset.\n\nPack: {}\nPack description: {}\nAsset facts: {}\n\nThe image is its thumbnail (a render for 3D models, a waveform for sounds).",
            a["pack"]["name"].as_str().unwrap_or(""),
            pack_desc.unwrap_or_else(|| "none yet".into()),
            facts
        );
        let image = match a["thumb"].as_str().and_then(ids::from_hex) {
            Some(h) => thumbs::get(th, &h)?.map(|webp| to_png(&webp)).transpose()?,
            None => None,
        };
        jobs.push(Job { id, prompt, image });
    }
    Ok(jobs)
}

fn to_png(webp: &[u8]) -> Result<Vec<u8>> {
    let img = image::load_from_memory_with_format(webp, image::ImageFormat::WebP)?;
    let mut out = Vec::new();
    img.write_to(&mut std::io::Cursor::new(&mut out), image::ImageFormat::Png)?;
    Ok(out)
}

/// Up to 8 thumbnails in a 4×2 grid of 192 px cells, as PNG.
fn contact_sheet(th: &Connection, hashes: &[Vec<u8>]) -> Result<Option<Vec<u8>>> {
    let mut imgs = Vec::new();
    for h in hashes.iter().take(8) {
        if let Some(webp) = thumbs::get(th, h)? {
            imgs.push(
                image::load_from_memory_with_format(&webp, image::ImageFormat::WebP)?.into_rgba8(),
            );
        }
    }
    if imgs.is_empty() {
        return Ok(None);
    }
    let cell = 192u32;
    let cols = imgs.len().min(4) as u32;
    let rows = imgs.len().div_ceil(4) as u32;
    let mut sheet =
        image::RgbaImage::from_pixel(cols * cell, rows * cell, image::Rgba([235, 235, 235, 255]));
    for (i, im) in imgs.iter().enumerate() {
        let scale = (cell as f32 / im.width().max(im.height()) as f32).min(4.0);
        let (w, h) = (
            ((im.width() as f32 * scale) as u32).max(1),
            ((im.height() as f32 * scale) as u32).max(1),
        );
        let filter = if scale > 1.0 {
            image::imageops::FilterType::Nearest
        } else {
            image::imageops::FilterType::Triangle
        };
        let r = image::imageops::resize(im, w.min(cell), h.min(cell), filter);
        let (x, y) = (
            (i as u32 % 4) * cell + (cell - r.width()) / 2,
            (i as u32 / 4) * cell + (cell - r.height()) / 2,
        );
        image::imageops::overlay(&mut sheet, &r, x as i64, y as i64);
    }
    let mut out = Vec::new();
    image::DynamicImage::ImageRgba8(sheet)
        .write_to(&mut std::io::Cursor::new(&mut out), image::ImageFormat::Png)?;
    Ok(Some(out))
}

async fn call_anthropic(client: &anthropic::Client, model: &str, j: &Job) -> Result<Answer> {
    use anthropic::types::beta::messages::{
        BetaBase64ImageSource, BetaBase64ImageSourceMediaType, BetaContentBlock,
        BetaContentBlockParam, BetaEffortLevel, BetaFallbacksParam, BetaJsonOutputFormat,
        BetaMessageParam, BetaOutputConfig, BetaStopReason, MessageCreateParams,
    };
    let mut content = Vec::new();
    if let Some(img) = &j.image {
        let src = BetaBase64ImageSource::builder()
            .data(base64::engine::general_purpose::STANDARD.encode(img))
            .media_type(BetaBase64ImageSourceMediaType::Png)
            .build();
        content.push(BetaContentBlockParam::image(src));
    }
    content.push(BetaContentBlockParam::text(j.prompt.clone()));
    let mut params =
        MessageCreateParams::new(model.to_string(), [BetaMessageParam::user(content)], 2000)
            .system(SYSTEM)
            .output_config(
                BetaOutputConfig::new()
                    .effort(BetaEffortLevel::Low)
                    .format(BetaJsonOutputFormat::new(schema())),
            );
    // Server-side fallback when a safety classifier declines (not offered on Haiku).
    if !model.contains("haiku") {
        params = params
            .add_beta("server-side-fallback-2026-07-01")
            .fallbacks(BetaFallbacksParam::Default);
    }
    let msg = client.beta().messages().create(params).await?;
    if msg.stop_reason == Some(BetaStopReason::Refusal) {
        bail!("the model declined this item");
    }
    let text: String = msg
        .content
        .iter()
        .filter_map(|b| match b {
            BetaContentBlock::Text(t) => Some(t.text.clone()),
            _ => None,
        })
        .collect();
    serde_json::from_str(&text).with_context(|| format!("unexpected reply: {}", trim(&text, 300)))
}

fn call_openai_compatible(
    provider: &str,
    model: &str,
    key: &str,
    prompt: &str,
    image: Option<&[u8]>,
) -> Result<Answer> {
    let url = match provider {
        "openai" => "https://api.openai.com/v1/chat/completions",
        "openrouter" => "https://openrouter.ai/api/v1/chat/completions",
        p => bail!("unknown provider {p}"),
    };
    let mut content = vec![json!({ "type": "text", "text": prompt })];
    if let Some(img) = image {
        content.push(json!({ "type": "image_url", "image_url": { "url": format!("data:image/png;base64,{}", base64::engine::general_purpose::STANDARD.encode(img)) } }));
    }
    let body = json!({
        "model": model,
        "messages": [ { "role": "system", "content": SYSTEM }, { "role": "user", "content": content } ],
        "response_format": { "type": "json_schema", "json_schema": { "name": "description", "strict": true, "schema": schema() } }
    });
    let mut last = None;
    for attempt in 0..4 {
        let resp = ureq::post(url)
            .header("Authorization", &format!("Bearer {key}"))
            .send_json(&body);
        match resp {
            Ok(mut r) => {
                let v: Value = r.body_mut().read_json()?;
                let text = v["choices"][0]["message"]["content"]
                    .as_str()
                    .unwrap_or_default();
                return serde_json::from_str(text)
                    .with_context(|| format!("unexpected reply: {}", trim(text, 300)));
            }
            Err(ureq::Error::StatusCode(429 | 500 | 502 | 503 | 529)) => {
                std::thread::sleep(std::time::Duration::from_secs(2u64.pow(attempt + 1)));
                last = Some(anyhow!("provider busy"));
            }
            Err(e) => return Err(e.into()),
        }
    }
    Err(last.unwrap_or_else(|| anyhow!("request failed")))
}
