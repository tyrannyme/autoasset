//! Where the app gets its data. Everything goes through [`Library`], so the local catalog
//! (in-process, v0) and a remote Autoasset over its HTTP API (v1) are interchangeable.
//!
//! The typed records below deserialize the same JSON the core's query functions return and the
//! HTTP API serves, so a remote implementation is a thin client over the same shapes.

use anyhow::{Context, Result};
use autoasset_core::query::{AssetQuery, PackQuery};
use autoasset_core::{db, ids, materialize, query, read};
use parking_lot::Mutex;
use rusqlite::Connection;
use serde::Deserialize;
use std::collections::HashSet;
use std::path::{Path, PathBuf};

pub type Hash = [u8; 32];

#[derive(Debug, Clone, Deserialize)]
pub struct Page<T> {
    pub total: Option<i64>,
    pub items: Vec<T>,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Counts {
    #[serde(default)]
    pub model: i64,
    #[serde(default)]
    pub image: i64,
    #[serde(default)]
    pub audio: i64,
    #[serde(default)]
    pub font: i64,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Note {
    pub value: serde_json::Value,
}

#[derive(Debug, Clone, Deserialize)]
pub struct SampleAsset {
    pub kind: String,
    pub thumb: Option<String>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct PackSummary {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub bytes: i64,
    #[serde(default)]
    pub assets: i64,
    #[serde(default)]
    pub counts: Counts,
    pub license: Option<String>,
    pub preview: Option<String>,
    #[serde(default)]
    pub added_at: i64,
    pub origin_url: Option<String>,
    pub description: Option<Note>,
}

impl PackSummary {
    pub fn description(&self) -> Option<&str> {
        self.description.as_ref().and_then(|n| n.value.as_str())
    }
}

#[derive(Debug, Clone, Deserialize)]
pub struct LicenseDetail {
    pub file: Option<String>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Location {
    pub location: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Document {
    pub path: String,
    pub role: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Pack {
    #[serde(flatten)]
    pub summary: PackSummary,
    pub license_detail: Option<LicenseDetail>,
    #[serde(default)]
    pub locations: Vec<Location>,
    #[serde(default)]
    pub documents: Vec<Document>,
    pub readme: Option<String>,
    #[serde(default)]
    pub sample_assets: Vec<SampleAsset>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct PackRef {
    pub id: Option<String>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct AssetSummary {
    pub id: String,
    pub name: String,
    pub kind: String,
    pub pack: PackRef,
    #[serde(default)]
    pub formats: Vec<String>,
    #[serde(default)]
    pub bytes: i64,
    pub license: Option<String>,
    pub path: String,
    pub thumb: Option<String>,
    pub width: Option<i64>,
    pub height: Option<i64>,
    pub duration: Option<f64>,
    pub triangles: Option<i64>,
    pub materials: Option<i64>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Asset {
    #[serde(flatten)]
    pub summary: AssetSummary,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Overview {
    pub packs: i64,
    pub assets: i64,
    #[serde(default)]
    pub packs_indexing: i64,
}

/// The catalog, wherever it lives.
pub trait Library: Send + Sync + 'static {
    fn overview(&self) -> Result<Overview>;
    fn packs(&self, q: &PackQuery) -> Result<Page<PackSummary>>;
    fn pack(&self, id: &str) -> Result<Option<Pack>>;
    fn assets(&self, q: &AssetQuery) -> Result<Page<AssetSummary>>;
    fn asset(&self, id: &str) -> Result<Option<Asset>>;
    /// WebP bytes for each hash that has a thumbnail.
    fn thumbs(&self, hashes: &[Hash]) -> Result<Vec<(Hash, Vec<u8>)>>;
    /// The bytes of an asset's main file.
    fn main_file(&self, asset_id: &str) -> Result<(String, Vec<u8>)>;
    /// Copy an asset and the files it needs into `dest`. Returns the copied paths, main file first.
    fn materialize(&self, asset_id: &str, dest: &Path) -> Result<Vec<PathBuf>>;
    /// The bytes of a file the pack lists (its readme or license), by its path in the library.
    fn pack_file(&self, pack_id: &str, path: &str) -> Result<Vec<u8>>;
    /// An asset's model, loaded with its textures, for the 3D preview.
    fn model_scene(&self, asset_id: &str) -> Result<autoasset_render::Scene>;
    /// Packs whose audio is mostly music (tracks of 30 s or more) rather than sound effects.
    fn music_packs(&self) -> Result<HashSet<String>>;
}

/// The catalog on this machine, read in-process.
pub struct LocalLibrary {
    home: PathBuf,
    catalog: Mutex<Vec<Connection>>,
    thumbs: Mutex<Vec<Connection>>,
}

impl LocalLibrary {
    pub fn open(home: PathBuf) -> Result<Self> {
        let c = db::open_catalog(&home, 16 * 1024)
            .with_context(|| format!("opening the catalog in {}", home.display()))?;
        let t = db::open_thumbs(&home, 16 * 1024)?;
        Ok(Self {
            home,
            catalog: Mutex::new(vec![c]),
            thumbs: Mutex::new(vec![t]),
        })
    }

    /// Resolve whole-pack shortcuts saved before the first corrected scan.
    pub fn repair_shortlists(&self, state: &mut crate::state::AppState) -> Result<()> {
        self.with_catalog(|c| {
            let mut q = c.prepare(
                "SELECT p.id,p.name FROM meta m,json_each(m.value) j JOIN packs p ON p.id=j.value
                 WHERE m.key='windows_pack/' || ?1 AND p.state='ready'",
            )?;
            for list in &mut state.shortlists {
                let mut items = Vec::new();
                for item in list.items.drain(..) {
                    if item.kind == "pack" {
                        let replacements = q
                            .query_map([&item.asset], |r| {
                                let mut new = item.clone();
                                new.asset = r.get(0)?;
                                new.pack = new.asset.clone();
                                new.name = r.get(1)?;
                                new.thumb = None;
                                Ok(new)
                            })?
                            .collect::<Result<Vec<_>, _>>()?;
                        if !replacements.is_empty() {
                            items.extend(replacements);
                            continue;
                        }
                    }
                    items.push(item);
                }
                let mut seen = HashSet::new();
                items.retain(|i| seen.insert(i.asset.clone()));
                list.items = items;
            }
            Ok(())
        })
    }

    fn with_catalog<T>(&self, f: impl FnOnce(&Connection) -> Result<T>) -> Result<T> {
        let c = match self.catalog.lock().pop() {
            Some(c) => c,
            None => db::open_catalog(&self.home, 16 * 1024)?,
        };
        let r = f(&c);
        let mut pool = self.catalog.lock();
        if pool.len() < 6 {
            pool.push(c);
        }
        r
    }

    fn with_thumbs<T>(&self, f: impl FnOnce(&Connection) -> Result<T>) -> Result<T> {
        let c = match self.thumbs.lock().pop() {
            Some(c) => c,
            None => db::open_thumbs(&self.home, 16 * 1024)?,
        };
        let r = f(&c);
        let mut pool = self.thumbs.lock();
        if pool.len() < 6 {
            pool.push(c);
        }
        r
    }
}

impl Library for LocalLibrary {
    fn overview(&self) -> Result<Overview> {
        self.with_catalog(|c| Ok(serde_json::from_value(query::overview(c)?)?))
    }

    fn packs(&self, q: &PackQuery) -> Result<Page<PackSummary>> {
        self.with_catalog(|c| Ok(serde_json::from_value(query::packs(c, q)?)?))
    }

    fn pack(&self, id: &str) -> Result<Option<Pack>> {
        self.with_catalog(|c| match query::pack(c, id)? {
            Some(v) => Ok(Some(serde_json::from_value(v)?)),
            None => Ok(None),
        })
    }

    fn assets(&self, q: &AssetQuery) -> Result<Page<AssetSummary>> {
        self.with_catalog(|c| Ok(serde_json::from_value(query::assets(c, q)?)?))
    }

    fn asset(&self, id: &str) -> Result<Option<Asset>> {
        self.with_catalog(|c| match query::asset(c, id)? {
            Some(v) => Ok(Some(serde_json::from_value(v)?)),
            None => Ok(None),
        })
    }

    fn thumbs(&self, hashes: &[Hash]) -> Result<Vec<(Hash, Vec<u8>)>> {
        self.with_thumbs(|t| {
            let mut out = Vec::with_capacity(hashes.len());
            let mut st = t.prepare_cached("SELECT data FROM thumbs WHERE hash = ?1")?;
            for h in hashes {
                let data: Option<Vec<u8>> =
                    rusqlite::OptionalExtension::optional(st.query_row([&h[..]], |r| r.get(0)))?;
                if let Some(d) = data {
                    out.push((*h, d));
                }
            }
            Ok(out)
        })
    }

    fn main_file(&self, asset_id: &str) -> Result<(String, Vec<u8>)> {
        let (root, path, ext) = self.with_catalog(|c| {
            let file: i64 = c.query_row(
                "SELECT f.id FROM assets a JOIN files f ON f.hash = a.primary_hash WHERE a.id = ?1 LIMIT 1",
                [asset_id],
                |r| r.get(0),
            )?;
            query::file_location(c, file)?.context("file not found")
        })?;
        Ok((ext, read::read(&root, &path)?))
    }

    fn materialize(&self, asset_id: &str, dest: &Path) -> Result<Vec<PathBuf>> {
        let report = self.with_catalog(|c| {
            materialize::materialize(
                c,
                asset_id,
                dest,
                &materialize::Options {
                    overwrite: true,
                    ..Default::default()
                },
            )
        })?;
        let mut files: Vec<(bool, PathBuf)> = report
            .copied
            .iter()
            .map(|c| (c.dependency, PathBuf::from(&c.to)))
            .collect();
        files.sort_by_key(|f| f.0);
        Ok(files.into_iter().map(|f| f.1).collect())
    }

    fn pack_file(&self, pack_id: &str, path: &str) -> Result<Vec<u8>> {
        let (root, path, _) = self.with_catalog(|c| {
            // An inherited license sits outside the pack, so look in every source the pack is in.
            let file: i64 = c.query_row(
                "SELECT id FROM files WHERE path = ?2
                 AND source_id IN (SELECT source_id FROM pack_roots WHERE pack_id = ?1) LIMIT 1",
                [pack_id, path],
                |r| r.get(0),
            )?;
            query::file_location(c, file)?.context("file not found")
        })?;
        read::read(&root, &path)
    }

    fn model_scene(&self, asset_id: &str) -> Result<autoasset_render::Scene> {
        // The asset's model files, best format for a preview first.
        let (root, path, ext, pf) = self.with_catalog(|c| {
            let mut st = c.prepare_cached(
                "SELECT f.id, f.ext, f.source_id, f.pack_id FROM asset_files af JOIN files f ON f.id = af.file_id
                 WHERE af.asset_id = ?1 AND f.kind = 'model'",
            )?;
            let rank = |e: &str| ["glb", "gltf", "fbx", "obj"].iter().position(|x| x.eq_ignore_ascii_case(e));
            let mut files: Vec<(i64, String, i64, Option<String>)> = st
                .query_map([asset_id], |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?)))?
                .collect::<Result<_, _>>()?;
            files.retain(|f| rank(&f.1).is_some());
            files.sort_by_key(|f| rank(&f.1));
            let (id, _, source, pack) = files.into_iter().next().context("no model file this preview can open")?;
            let (root, path, ext) = query::file_location(c, id)?.context("file not found")?;
            let mut st = c.prepare_cached("SELECT path FROM files WHERE source_id = ?1 AND pack_id = ?2")?;
            let paths: Vec<String> = st
                .query_map(rusqlite::params![source, pack], |r| r.get(0))?
                .collect::<Result<_, _>>()?;
            Ok((root, path, ext, read::PackFiles::new(paths.iter().map(|s| s.as_str()))))
        })?;
        let bytes = read::read(&root, &path)?;
        let format = autoasset_render::ModelFormat::from_ext(&ext).context("unsupported model")?;
        let resolver = read::PackResolver {
            root: &root,
            from: &path,
            files: &pf,
        };
        autoasset_render::load_scene(format, &bytes, &resolver, None)
    }

    fn music_packs(&self) -> Result<HashSet<String>> {
        self.with_catalog(|c| {
            let mut st = c.prepare_cached(
                "SELECT pack_id FROM assets WHERE kind = 'audio' GROUP BY pack_id
                 HAVING avg(coalesce(duration, 0) >= 30) > 0.5",
            )?;
            let ids = st
                .query_map([], |r| r.get::<_, String>(0))?
                .collect::<Result<_, _>>()?;
            Ok(ids)
        })
    }
}

pub fn parse_hash(hex: &str) -> Option<Hash> {
    ids::from_hex(hex)
}

/// The library the app is showing, reachable from anywhere that has the app.
pub struct Current(pub std::sync::Arc<dyn Library>);
impl gpui_kit::Global for Current {}

pub fn global(cx: &gpui_kit::App) -> std::sync::Arc<dyn Library> {
    cx.global::<Current>().0.clone()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::state::AppState;

    #[test]
    fn split_pack_shortcut_expands_once() -> Result<()> {
        let home = std::env::temp_dir().join(format!("autoasset-list-{}", std::process::id()));
        let lib = LocalLibrary::open(home.clone())?;
        lib.with_catalog(|c| {
            c.execute_batch(
                r#"
                INSERT INTO meta VALUES('windows_pack/old', '["a","b"]');
                INSERT INTO packs(id,name,state,added_at,updated_at)
                VALUES('a','First','ready',0,0),('b','Second','ready',0,0);
            "#,
            )?;
            Ok(())
        })?;
        let mut state: AppState = serde_json::from_str(
            r#"{"shortlists":[{"name":"Test","items":[
            {"asset":"old","pack":"old","name":"Merged","kind":"pack"},
            {"asset":"b","pack":"b","name":"Second","kind":"pack"}
        ]}]}"#,
        )?;
        lib.repair_shortlists(&mut state)?;
        lib.repair_shortlists(&mut state)?;
        let mut ids: Vec<_> = state.shortlists[0]
            .items
            .iter()
            .map(|i| i.asset.as_str())
            .collect();
        ids.sort();
        assert_eq!(ids, ["a", "b"]);
        drop(lib);
        std::fs::remove_dir_all(home)?;
        Ok(())
    }
}
