//! Thumbnails: pack previews and images first, then 3D models, then audio waveforms. That order
//! makes the most of the library browsable soonest: images are the bulk and cheap to shrink.
//! Thumbnails are WebP, at most 256 px on a side, stored by content hash in `thumbs.sqlite`.

use crate::classify::Kind;
use crate::db;
use crate::ids::Hash;
use crate::read::{self, PackFiles, PackResolver};
use anyhow::{Result, anyhow};
use crossbeam_channel as chan;
use image::{DynamicImage, RgbaImage};
use rayon::prelude::*;
use rusqlite::params;
use serde::Serialize;
use std::collections::{BTreeMap, HashMap};
use std::io::Cursor;
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::time::Instant;

pub const SIZE: u32 = 256;

/// Decoded textures shared across model renders: models in a pack reuse the same files.
static TEXTURES: std::sync::LazyLock<autoasset_render::TextureCache> =
    std::sync::LazyLock::new(|| autoasset_render::TextureCache::new(256));

pub fn can_thumbnail(kind: Kind, ext: &str) -> bool {
    match kind {
        Kind::Image => matches!(
            ext,
            "png"
                | "jpg"
                | "jpeg"
                | "gif"
                | "bmp"
                | "tga"
                | "webp"
                | "tif"
                | "tiff"
                | "qoi"
                | "ico"
                | "hdr"
                | "exr"
        ),
        Kind::Model => matches!(ext, "glb" | "gltf" | "fbx" | "obj"),
        Kind::Audio => matches!(ext, "wav" | "ogg" | "mp3" | "flac"),
        _ => false,
    }
}

#[derive(Debug, Default, Serialize)]
pub struct ThumbReport {
    pub made: u64,
    pub failed: u64,
    pub by_kind: BTreeMap<String, (u64, f64)>,
    pub bytes_written: u64,
    pub seconds: f64,
}

struct Job {
    hash: Hash,
    kind: Kind,
    ext: String,
    root: PathBuf,
    path: String,
    pack_id: Option<String>,
    source_id: i64,
}

/// Make every missing thumbnail that an asset or pack uses. `kinds` limits the work (all if empty).
pub fn generate(
    home: &Path,
    threads: usize,
    kinds: &[Kind],
    stop: Arc<AtomicBool>,
    progress: Option<Arc<crate::index::Progress>>,
) -> Result<ThumbReport> {
    let t0 = Instant::now();
    let c = db::open_catalog(home, 16 * 1024)?;
    let mut jobs: Vec<(u8, Job)> = Vec::new();
    {
        // One readable location per wanted blob. Order: pack previews, images, models, audio.
        let mut st = c.prepare(
            "WITH wanted(hash, pri) AS (
               SELECT preview_hash, 0 FROM packs WHERE preview_hash IS NOT NULL
               UNION ALL SELECT thumb_hash, CASE kind WHEN 'image' THEN 1 WHEN 'model' THEN 2 ELSE 3 END
                 FROM assets WHERE thumb_hash IS NOT NULL)
             SELECT b.hash, b.kind, b.ext, min(w.pri),
                    (SELECT f.id FROM files f WHERE f.hash = b.hash AND f.error IS NULL LIMIT 1) AS fid
             FROM wanted w JOIN blobs b ON b.hash = w.hash
             WHERE b.thumb = 0 GROUP BY b.hash",
        )?;
        let mut loc = c.prepare("SELECT f.path, f.pack_id, s.path, s.id FROM files f JOIN sources s ON s.id = f.source_id WHERE f.id = ?1")?;
        let rows: Vec<(Hash, String, String, u8, Option<i64>)> = st
            .query_map([], |r| {
                Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?, r.get(4)?))
            })?
            .collect::<Result<_, _>>()?;
        for (hash, kind, ext, pri, fid) in rows {
            let Some(fid) = fid else { continue };
            let kind = Kind::parse(&kind).unwrap_or(Kind::Other);
            if !kinds.is_empty() && !kinds.contains(&kind) {
                continue;
            }
            let (path, pack_id, root, source_id): (String, Option<String>, String, i64) =
                loc.query_row([fid], |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?)))?;
            jobs.push((
                pri,
                Job {
                    hash,
                    kind,
                    ext,
                    root: PathBuf::from(root),
                    path,
                    pack_id,
                    source_id,
                },
            ));
        }
    }
    drop(c);
    // Within a priority, keep files of one archive and one pack together.
    jobs.sort_by(|a, b| (a.0, &a.1.pack_id, &a.1.path).cmp(&(b.0, &b.1.pack_id, &b.1.path)));
    if let Some(p) = &progress {
        p.set_phase("thumbnails");
        p.files_total.store(jobs.len() as u64, Relaxed);
        p.files_done.store(0, Relaxed);
    }

    let (tx, rx) = chan::bounded::<(Hash, Kind, Result<(u32, u32, Vec<u8>)>, f64)>(1024);
    let home_w = home.to_path_buf();
    let writer = std::thread::spawn(move || -> Result<ThumbReport> {
        let mut cat = db::open_catalog(&home_w, 8 * 1024)?;
        let mut th = db::open_thumbs(&home_w, 8 * 1024)?;
        let mut rep = ThumbReport::default();
        let mut batch = Vec::new();
        let mut flush = |batch: &mut Vec<(Hash, Kind, Result<(u32, u32, Vec<u8>)>, f64)>,
                         rep: &mut ThumbReport|
         -> Result<()> {
            let t1 = th.transaction()?;
            let t2 = cat.transaction()?;
            {
                let mut ins = t1.prepare_cached(
                    "INSERT OR REPLACE INTO thumbs(hash, width, height, data) VALUES(?1,?2,?3,?4)",
                )?;
                let mut mark = t2.prepare_cached("UPDATE blobs SET thumb = ?2 WHERE hash = ?1")?;
                for (h, kind, r, secs) in batch.drain(..) {
                    let e = rep.by_kind.entry(kind.as_str().to_string()).or_default();
                    match r {
                        Ok((w, hgt, data)) => {
                            rep.bytes_written += data.len() as u64;
                            ins.execute(params![&h[..], w, hgt, data])?;
                            mark.execute(params![&h[..], 1])?;
                            rep.made += 1;
                            e.0 += 1;
                            e.1 += secs;
                        }
                        Err(_) => {
                            mark.execute(params![&h[..], 2])?;
                            rep.failed += 1;
                        }
                    }
                }
            }
            t1.commit()?;
            t2.commit()?;
            Ok(())
        };
        for m in rx {
            batch.push(m);
            if batch.len() >= 256 {
                flush(&mut batch, &mut rep)?;
            }
        }
        flush(&mut batch, &mut rep)?;
        Ok(rep)
    });

    let pool = rayon::ThreadPoolBuilder::new()
        .num_threads(threads.max(1))
        .build()?;
    let pack_files: parking_lot::Mutex<HashMap<(i64, String), Arc<PackFiles>>> = Default::default();
    let home_r = home.to_path_buf();
    pool.install(|| {
        jobs.par_iter().with_min_len(8).for_each(|(_, j)| {
            if stop.load(Relaxed) {
                return;
            }
            let t = Instant::now();
            let r = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                make(&home_r, j, &pack_files)
            }))
            .unwrap_or_else(|_| Err(anyhow!("thumbnailer panicked")));
            if let Some(p) = &progress {
                p.files_done.fetch_add(1, Relaxed);
            }
            let _ = tx.send((j.hash, j.kind, r, t.elapsed().as_secs_f64()));
        });
    });
    drop(tx);
    let mut rep = writer
        .join()
        .map_err(|_| anyhow!("thumbnail writer panicked"))??;
    rep.seconds = t0.elapsed().as_secs_f64();
    Ok(rep)
}

fn make(
    home: &Path,
    j: &Job,
    cache: &parking_lot::Mutex<HashMap<(i64, String), Arc<PackFiles>>>,
) -> Result<(u32, u32, Vec<u8>)> {
    let bytes = read::read(&j.root, &j.path)?;
    let img = match j.kind {
        Kind::Image => image_thumb(&bytes, &j.ext)?,
        Kind::Model => {
            let pf = match &j.pack_id {
                Some(pid) => {
                    let key = (j.source_id, pid.clone());
                    let hit = cache.lock().get(&key).cloned();
                    match hit {
                        Some(pf) => pf,
                        None => {
                            let c = db::open_catalog(home, 1024)?;
                            let mut st = c.prepare_cached(
                                "SELECT path FROM files WHERE source_id = ?1 AND pack_id = ?2",
                            )?;
                            let paths: Vec<String> = st
                                .query_map(params![j.source_id, pid], |r| r.get(0))?
                                .collect::<Result<_, _>>()?;
                            let pf = Arc::new(PackFiles::new(paths.iter().map(|s| s.as_str())));
                            let mut g = cache.lock();
                            if g.len() > 64 {
                                g.clear();
                            }
                            g.insert(key, pf.clone());
                            pf
                        }
                    }
                }
                None => Arc::new(PackFiles::default()),
            };
            let fmt = autoasset_render::ModelFormat::from_ext(&j.ext)
                .ok_or_else(|| anyhow!("unsupported model"))?;
            let resolver = PackResolver {
                root: &j.root,
                from: &j.path,
                files: &pf,
            };
            autoasset_render::render_cached(fmt, &bytes, &resolver, SIZE, Some(&TEXTURES))?.1
        }
        Kind::Audio => waveform(bytes, &j.ext)?,
        _ => return Err(anyhow!("no thumbnail for this kind")),
    };
    encode(&img)
}

pub fn encode(img: &RgbaImage) -> Result<(u32, u32, Vec<u8>)> {
    let mut out = Vec::new();
    image::codecs::webp::WebPEncoder::new_lossless(&mut out).encode(
        img.as_raw(),
        img.width(),
        img.height(),
        image::ExtendedColorType::Rgba8,
    )?;
    Ok((img.width(), img.height(), out))
}

pub fn image_thumb(bytes: &[u8], ext: &str) -> Result<RgbaImage> {
    let fmt =
        image::ImageFormat::from_extension(ext).ok_or_else(|| anyhow!("unknown image format"))?;
    let mut reader = image::ImageReader::with_format(Cursor::new(bytes), fmt);
    let mut limits = image::Limits::default();
    limits.max_alloc = Some(768 * 1024 * 1024);
    limits.max_image_width = Some(32768);
    limits.max_image_height = Some(32768);
    reader.limits(limits);
    let img = reader.decode()?;
    Ok(fit(img))
}

fn fit(img: DynamicImage) -> RgbaImage {
    let (w, h) = (img.width(), img.height());
    if w <= SIZE && h <= SIZE {
        return img.into_rgba8();
    }
    // Area-averaging shrink keeps pixel art readable and is fast.
    img.thumbnail(SIZE, SIZE).into_rgba8()
}

/// Decode audio to mono peaks and draw a waveform.
/// Takes the file by value: decoding reads it in place rather than from a second copy.
pub fn waveform(bytes: Vec<u8>, ext: &str) -> Result<RgbaImage> {
    use symphonia::core::codecs::audio::AudioDecoderOptions;
    use symphonia::core::formats::probe::Hint;
    use symphonia::core::formats::{FormatOptions, TrackType};
    use symphonia::core::io::MediaSourceStream;
    use symphonia::core::meta::MetadataOptions;
    let mss = MediaSourceStream::new(Box::new(Cursor::new(bytes)), Default::default());
    let mut hint = Hint::new();
    hint.with_extension(ext);
    let mut format = symphonia::default::get_probe().probe(
        &hint,
        mss,
        FormatOptions::default(),
        MetadataOptions::default(),
    )?;
    let track = format
        .default_track(TrackType::Audio)
        .ok_or_else(|| anyhow!("no audio track"))?;
    let tid = track.id;
    let params = track
        .codec_params
        .as_ref()
        .and_then(|p| p.audio())
        .ok_or_else(|| anyhow!("no audio params"))?
        .clone();
    let mut dec = symphonia::default::get_codecs()
        .make_audio_decoder(&params, &AudioDecoderOptions::default())?;
    let ch = params
        .channels
        .as_ref()
        .map(|c| c.count())
        .unwrap_or(1)
        .max(1);
    let mut mono: Vec<f32> = Vec::new();
    let mut buf: Vec<f32> = Vec::new();
    // Keep at most ~4M mono samples; long music is decimated as it decodes.
    let mut stride = 1usize;
    let mut k = 0usize;
    while let Ok(Some(p)) = format.next_packet() {
        if p.track_id != tid {
            continue;
        }
        let Ok(ab) = dec.decode(&p) else { continue };
        ab.copy_to_vec_interleaved(&mut buf);
        for fr in buf.chunks(ch) {
            if k.is_multiple_of(stride) {
                let peak = fr.iter().fold(0f32, |m, s| m.max(s.abs()));
                mono.push(peak);
            }
            k += 1;
        }
        if mono.len() > 4_000_000 {
            mono = mono
                .chunks(2)
                .map(|c| c.iter().fold(0f32, |m, s| m.max(*s)))
                .collect();
            stride *= 2;
        }
    }
    if mono.is_empty() {
        return Err(anyhow!("no samples decoded"));
    }
    Ok(draw_wave(&mono))
}

fn draw_wave(peaks: &[f32]) -> RgbaImage {
    let (w, h) = (SIZE, SIZE / 2);
    let mut img = RgbaImage::new(w, h);
    let max = peaks.iter().fold(0f32, |m, s| m.max(*s)).max(1e-4);
    let per = peaks.len() as f64 / w as f64;
    let mid = h as f32 / 2.0;
    for x in 0..w {
        let a = (x as f64 * per) as usize;
        let b = (((x + 1) as f64 * per) as usize).clamp(a + 1, peaks.len());
        let p = peaks[a.min(peaks.len() - 1)..b]
            .iter()
            .fold(0f32, |m, s| m.max(*s))
            / max;
        let half = (p * (mid - 2.0)).max(0.5);
        let (y0, y1) = (
            (mid - half).floor() as u32,
            ((mid + half).ceil() as u32).min(h - 1),
        );
        for y in y0..=y1 {
            img.put_pixel(x, y, image::Rgba([96, 165, 250, 255]));
        }
    }
    img
}

/// Fetch one thumbnail's WebP bytes.
pub fn get(th: &rusqlite::Connection, hash: &[u8]) -> Result<Option<Vec<u8>>> {
    use rusqlite::OptionalExtension;
    Ok(th
        .prepare_cached("SELECT data FROM thumbs WHERE hash = ?1")?
        .query_row([hash], |r| r.get(0))
        .optional()?)
}
