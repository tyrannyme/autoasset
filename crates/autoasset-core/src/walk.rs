//! Listing a source folder, including the members of ZIP archives.

use crate::classify::{self, Kind};
use anyhow::Result;
use jwalk::{Parallelism, WalkDirGeneric};
use std::fs::File;
use std::path::Path;

/// A file's modification time in nanoseconds since the epoch, negative before it; 0 if unknown.
fn mtime_nanos(m: &std::fs::Metadata) -> i64 {
    match m
        .modified()
        .map(|t| t.duration_since(std::time::UNIX_EPOCH))
    {
        Ok(Ok(d)) => d.as_nanos() as i64,
        Ok(Err(e)) => -(e.duration().as_nanos() as i64),
        Err(_) => 0,
    }
}

/// Separator between an archive's path and a member's path inside it.
pub const ARCHIVE_SEP: &str = "!/";

#[derive(Debug, Clone)]
pub struct Entry {
    /// Relative to the source root, `/`-separated. Members of archives are `dir/pack.zip!/inner/file.png`.
    pub path: String,
    pub size: u64,
    /// Nanoseconds since the epoch. Archive members carry their archive's mtime.
    pub mtime: i64,
}

impl Entry {
    pub fn name(&self) -> &str {
        self.path.rsplit('/').next().unwrap_or(&self.path)
    }
    pub fn archive_path(&self) -> Option<&str> {
        self.path.find(ARCHIVE_SEP).map(|i| &self.path[..i])
    }
}

#[derive(Debug, Default, Clone, serde::Serialize)]
pub struct WalkStats {
    pub files_seen: u64,
    pub dirs_seen: u64,
    pub hidden_files: u64,
    pub skipped_dirs: u64,
    pub symlinks: u64,
    pub unreadable: u64,
    pub bytes_seen: u64,
}

type Cs = ((), Option<(u64, i64)>);

/// Only native separators change. On Unix a backslash belongs to the filename.
pub(crate) fn catalog_path(path: &str) -> String {
    if cfg!(windows) {
        path.replace('\\', "/")
    } else {
        path.to_owned()
    }
}

/// Walk `root`, returning every non-hidden file (sorted by path) and statistics.
/// `exclude` holds relative paths to skip (folders or files).
pub fn walk(root: &Path, exclude: &[String], threads: usize) -> Result<(Vec<Entry>, WalkStats)> {
    let root_owned = root.to_path_buf();
    let excl: Vec<String> = exclude
        .iter()
        .map(|e| catalog_path(e).trim_matches('/').to_string())
        .collect();
    let walker = WalkDirGeneric::<Cs>::new(root)
        .skip_hidden(false)
        .follow_links(false)
        .sort(false)
        .parallelism(Parallelism::RayonNewPool(threads.max(1)))
        .process_read_dir(move |_depth, dir, _state, children| {
            let rel_dir = dir
                .strip_prefix(&root_owned)
                .ok()
                .and_then(Path::to_str)
                .map(catalog_path);
            children.retain(|c| {
                let Ok(c) = c else { return true };
                let name = c.file_name.to_string_lossy();
                if c.file_type.is_dir() && classify::is_skipped_dir(&name) {
                    return false;
                }
                if let Some(rd) = &rel_dir {
                    let rel = if rd.is_empty() {
                        name.to_string()
                    } else {
                        format!("{rd}/{name}")
                    };
                    if excl.contains(&rel) {
                        return false;
                    }
                }
                true
            });
            for c in children.iter_mut().flatten() {
                if c.file_type.is_file()
                    && let Ok(m) = std::fs::symlink_metadata(c.path())
                {
                    c.client_state = Some((m.len(), mtime_nanos(&m)));
                }
            }
        });

    let mut out = Vec::new();
    let mut st = WalkStats::default();
    for e in walker {
        let Ok(e) = e else {
            st.unreadable += 1;
            continue;
        };
        if e.depth == 0 {
            continue;
        }
        if e.file_type.is_dir() {
            st.dirs_seen += 1;
            continue;
        }
        if e.file_type.is_symlink() {
            st.symlinks += 1;
            continue;
        }
        let Some((size, mtime)) = e.client_state else {
            st.unreadable += 1;
            continue;
        };
        st.files_seen += 1;
        st.bytes_seen += size;
        let name = e.file_name.to_string_lossy();
        let kind = classify::kind_of_ext(&classify::ext_of(&name));
        if classify::is_junk_name(&name) || kind == Kind::Engine {
            st.hidden_files += 1;
            continue;
        }
        let full = e.path();
        let Ok(rel) = full.strip_prefix(root) else {
            continue;
        };
        let Some(rel) = rel.to_str() else {
            st.unreadable += 1;
            continue;
        };
        out.push(Entry {
            path: catalog_path(rel),
            size,
            mtime,
        });
    }
    out.sort_unstable_by(|a, b| a.path.cmp(&b.path));
    Ok((out, st))
}

pub fn is_zip(path: &str) -> bool {
    path.len() > 4
        && path.as_bytes()[path.len() - 4..].eq_ignore_ascii_case(b".zip")
        && !path.contains(ARCHIVE_SEP)
}

/// List the members of a ZIP from its central directory, without decompressing anything.
/// Hidden members are dropped; the count of dropped members is returned too.
pub fn list_zip(root: &Path, zip: &Entry) -> Result<(Vec<Entry>, u64)> {
    let f = File::open(root.join(&zip.path))?;
    let mut ar = zip::ZipArchive::new(std::io::BufReader::new(f))?;
    let mut out = Vec::with_capacity(ar.len());
    let mut hidden = 0;
    for i in 0..ar.len() {
        let m = ar.by_index_raw(i)?;
        if m.is_dir() {
            continue;
        }
        let inner = m.name()?.replace('\\', "/");
        let inner = inner.trim_start_matches('/');
        if inner.split('/').rev().skip(1).any(classify::is_skipped_dir) {
            hidden += 1;
            continue;
        }
        let name = inner.rsplit('/').next().unwrap_or(inner);
        if name.is_empty() {
            continue;
        }
        let kind = classify::kind_of_ext(&classify::ext_of(name));
        if classify::is_junk_name(name) || kind == Kind::Engine {
            hidden += 1;
            continue;
        }
        out.push(Entry {
            path: format!("{}{}{}", zip.path, ARCHIVE_SEP, inner),
            size: m.size(),
            mtime: zip.mtime,
        });
    }
    out.sort_unstable_by(|a, b| a.path.cmp(&b.path));
    out.dedup_by(|a, b| a.path == b.path);
    Ok((out, hidden))
}
