//! Copy an asset, and everything it needs, into a project folder.

use crate::read::{self, PackFiles};
use anyhow::{Result, bail};
use rusqlite::{Connection, params};
use serde::Serialize;
use serde_json::Value;
use std::collections::BTreeSet;
use std::path::{Path, PathBuf};

#[derive(Debug, Default, Clone)]
pub struct Options {
    /// Formats to copy (e.g. `glb`, `png`). Default: the asset's primary format.
    pub formats: Vec<String>,
    /// Copy every file of the asset in every format.
    pub all: bool,
    pub overwrite: bool,
    /// Also copy the pack's license file.
    pub license: bool,
}

#[derive(Debug, Default, Serialize)]
pub struct Report {
    pub asset: String,
    pub name: String,
    pub pack: String,
    pub license: Option<String>,
    pub copied: Vec<Copied>,
    pub skipped_existing: Vec<String>,
    pub missing_references: Vec<String>,
    pub bytes: u64,
}

#[derive(Debug, Serialize)]
pub struct Copied {
    pub from: String,
    pub to: String,
    pub dependency: bool,
}

struct F {
    path: String,
    ext: String,
    info: Option<String>,
    is_primary: bool,
}

pub fn materialize(c: &Connection, asset_id: &str, dest: &Path, opts: &Options) -> Result<Report> {
    let (name, pack_id, pack_name, lic, lic_file, primary_ext): (
        String,
        String,
        String,
        Option<String>,
        Option<String>,
        String,
    ) = c
        .query_row(
            "SELECT a.name, a.pack_id, p.name, coalesce(p.license_note, p.license), p.license_file,
                    (SELECT f.ext FROM files f WHERE f.hash = a.primary_hash LIMIT 1)
             FROM assets a JOIN packs p ON p.id = a.pack_id WHERE a.id = ?1",
            [asset_id],
            |r| {
                Ok((
                    r.get(0)?,
                    r.get(1)?,
                    r.get(2)?,
                    r.get(3)?,
                    r.get(4)?,
                    r.get(5)?,
                ))
            },
        )
        .map_err(|_| anyhow::anyhow!("no asset with id {asset_id}"))?;

    // Never write into a library folder.
    let dest = absolute(dest)?;
    let mut st = c.prepare("SELECT id, path FROM sources")?;
    let sources: Vec<(i64, PathBuf)> = st
        .query_map([], |r| {
            Ok((r.get(0)?, PathBuf::from(r.get::<_, String>(1)?)))
        })?
        .collect::<Result<_, _>>()?;
    for (_, s) in &sources {
        if dest.starts_with(s) {
            bail!(
                "refusing to write inside a library folder ({})",
                s.display()
            );
        }
    }

    // The asset's files at its shown location (one copy of each).
    let mut st = c.prepare(
        "SELECT f.source_id, f.path, f.ext, b.info, f.hash = a.primary_hash FROM asset_files af
         JOIN files f ON f.id = af.file_id JOIN assets a ON a.id = af.asset_id LEFT JOIN blobs b ON b.hash = f.hash
         WHERE af.asset_id = ?1 AND f.pack_id = ?2 ORDER BY f.path",
    )?;
    let rows: Vec<(i64, F)> = st
        .query_map(params![asset_id, pack_id], |r| {
            Ok((
                r.get(0)?,
                F {
                    path: r.get(1)?,
                    ext: r.get(2)?,
                    info: r.get(3)?,
                    is_primary: r.get(4)?,
                },
            ))
        })?
        .collect::<Result<_, _>>()?;
    let Some(src_id) = rows.first().map(|r| r.0) else {
        bail!("asset has no readable files")
    };
    let root = sources
        .iter()
        .find(|s| s.0 == src_id)
        .map(|s| s.1.clone())
        .unwrap();
    let files: Vec<F> = rows
        .into_iter()
        .filter(|r| r.0 == src_id)
        .map(|r| r.1)
        .collect();
    let formats: Vec<String> = if opts.formats.is_empty() {
        vec![primary_ext.clone()]
    } else {
        opts.formats.iter().map(|f| f.to_lowercase()).collect()
    };
    let chosen: Vec<&F> = files
        .iter()
        .filter(|f| opts.all || formats.contains(&f.ext) || (formats.is_empty() && f.is_primary))
        .collect();
    if chosen.is_empty() {
        let have: BTreeSet<&str> = files.iter().map(|f| f.ext.as_str()).collect();
        bail!(
            "asset has no {} file; it has: {}",
            formats.join("/"),
            have.into_iter().collect::<Vec<_>>().join(", ")
        );
    }

    // Dependencies: textures and side files that models refer to.
    let mut st = c.prepare("SELECT path FROM files WHERE source_id = ?1 AND pack_id = ?2")?;
    let pack_paths: Vec<String> = st
        .query_map(params![src_id, pack_id], |r| r.get(0))?
        .collect::<Result<_, _>>()?;
    let pf = PackFiles::new(pack_paths.iter().map(|s| s.as_str()));
    let mut rep = Report {
        asset: asset_id.into(),
        name,
        pack: pack_name,
        license: lic,
        ..Default::default()
    };
    let mut to_copy: Vec<(String, bool)> = chosen.iter().map(|f| (f.path.clone(), false)).collect();
    let mut queue: Vec<(String, Option<String>)> = chosen
        .iter()
        .map(|f| (f.path.clone(), f.info.clone()))
        .collect();
    while let Some((from, info)) = queue.pop() {
        let Some(info) = info.and_then(|s| serde_json::from_str::<Value>(&s).ok()) else {
            continue;
        };
        let refs: Vec<String> = ["textures", "external_files"]
            .iter()
            .flat_map(|k| info[*k].as_array().cloned().unwrap_or_default())
            .filter_map(|v| v.as_str().map(String::from))
            .collect();
        for r in refs {
            if r.starts_with("data:") {
                continue;
            }
            match pf.resolve(&from, &r) {
                Some(p) if !to_copy.iter().any(|(x, _)| *x == p) => {
                    let sub: Option<String> = c
                        .query_row("SELECT b.info FROM files f JOIN blobs b ON b.hash = f.hash WHERE f.source_id = ?1 AND f.path = ?2", params![src_id, p], |r| r.get(0))
                        .unwrap_or(None);
                    to_copy.push((p.clone(), true));
                    queue.push((p, sub));
                }
                Some(_) => {}
                None => rep.missing_references.push(r),
            }
        }
    }
    if opts.license
        && let Some(l) = lic_file
        && !to_copy.iter().any(|(x, _)| *x == l)
        && pack_paths.contains(&l)
    {
        to_copy.push((l, true));
    }

    // Keep the layout below the files' common folder, so relative references still work.
    let base = common_dir(to_copy.iter().map(|(p, _)| p.as_str()));
    std::fs::create_dir_all(&dest)?;
    for (p, dep) in &to_copy {
        let rel = p.strip_prefix(&base).unwrap_or(p).trim_start_matches('/');
        let rel = rel.replace(crate::walk::ARCHIVE_SEP, "/");
        let out = dest.join(&rel);
        if out.exists() && !opts.overwrite {
            rep.skipped_existing.push(out.display().to_string());
            continue;
        }
        rep.bytes += read::copy_to(&root, p, &out)?;
        rep.copied.push(Copied {
            from: format!("{}/{}", root.display(), p),
            to: out.display().to_string(),
            dependency: *dep,
        });
    }
    Ok(rep)
}

fn common_dir<'a>(paths: impl Iterator<Item = &'a str>) -> String {
    let mut common: Option<Vec<&str>> = None;
    for p in paths {
        let dir: Vec<&str> = crate::packs::parent_of(p)
            .split('/')
            .filter(|s| !s.is_empty())
            .collect();
        common = Some(match common {
            None => dir,
            Some(c) => c
                .iter()
                .zip(dir.iter())
                .take_while(|(a, b)| a == b)
                .map(|(a, _)| *a)
                .collect(),
        });
    }
    common.map(|c| c.join("/")).unwrap_or_default()
}

fn absolute(p: &Path) -> Result<PathBuf> {
    use std::path::Component;
    let p = if p.is_absolute() {
        p.to_path_buf()
    } else {
        std::env::current_dir()?.join(p)
    };
    // Resolve one component at a time, as the kernel does: symlinks in the existing part
    // are followed and `..` steps back from the real folder, so the library check can't
    // be dodged with `x/../library` or a link.
    let mut out = PathBuf::new();
    for c in p.components() {
        match c {
            Component::CurDir => {}
            Component::ParentDir => {
                out.pop();
            }
            c => {
                out.push(c);
                if let Ok(real) = out.canonicalize() {
                    out = real;
                }
            }
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::absolute;

    #[cfg(unix)]
    #[test]
    fn absolute_resolves_dots_and_links() {
        let d = std::env::temp_dir().join(format!("autoasset-abs-{}", std::process::id()));
        std::fs::create_dir_all(d.join("lib")).unwrap();
        let d = d.canonicalize().unwrap();
        std::os::unix::fs::symlink(d.join("lib"), d.join("link")).unwrap();
        assert_eq!(absolute(&d.join("nope/../lib/x")).unwrap(), d.join("lib/x"));
        assert_eq!(absolute(&d.join("link/y")).unwrap(), d.join("lib/y"));
        assert_eq!(absolute(&d.join("lib/./a/b")).unwrap(), d.join("lib/a/b"));
        std::fs::remove_dir_all(&d).unwrap();
    }
}
