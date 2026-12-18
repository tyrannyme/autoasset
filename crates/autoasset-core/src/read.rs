//! Reading file contents, from disk or from inside a ZIP, without extracting anything.

use crate::walk::ARCHIVE_SEP;
use anyhow::{Context, Result, bail};
use std::cell::RefCell;
use std::collections::HashMap;
use std::fs::File;
use std::io::{BufReader, Read};
use std::path::{Path, PathBuf};

/// Files larger than this are hashed in a stream and get no deep metadata.
pub const MAX_IN_MEMORY: u64 = 512 * 1024 * 1024;

type Archive = zip::ZipArchive<BufReader<File>>;

thread_local! {
    // The last ZIP each thread opened. Work is ordered by archive, so this is nearly always a hit.
    static ZIP: RefCell<Option<(PathBuf, Archive)>> = const { RefCell::new(None) };
}

fn with_zip<T>(zip_path: &Path, f: impl FnOnce(&mut Archive) -> Result<T>) -> Result<T> {
    ZIP.with(|cell| {
        let mut slot = cell.borrow_mut();
        let hit = matches!(&*slot, Some((p, _)) if p == zip_path);
        if !hit {
            let file =
                File::open(zip_path).with_context(|| format!("opening {}", zip_path.display()))?;
            let ar = zip::ZipArchive::new(BufReader::with_capacity(256 * 1024, file))?;
            *slot = Some((zip_path.to_path_buf(), ar));
        }
        let (_, ar) = slot.as_mut().unwrap();
        f(ar)
    })
}

/// Split `a/b.zip!/c/d.png` into (`a/b.zip`, `c/d.png`).
pub fn split_archive(path: &str) -> Option<(&str, &str)> {
    let i = path.find(ARCHIVE_SEP)?;
    Some((&path[..i], &path[i + ARCHIVE_SEP.len()..]))
}

fn zip_member_index(ar: &mut Archive, inner: &str) -> Result<usize> {
    if let Some(i) = ar.index_for_name(inner) {
        return Ok(i);
    }
    // Members stored with backslashes.
    let alt = inner.replace('/', "\\");
    if let Some(i) = ar.index_for_name(&alt) {
        return Ok(i);
    }
    bail!("{inner} not found in archive")
}

/// Read a whole file. `path` is relative to `root` and may point inside a ZIP.
pub fn read(root: &Path, path: &str) -> Result<Vec<u8>> {
    if let Some((zip, inner)) = split_archive(path) {
        let zp = root.join(zip);
        return with_zip(&zp, |ar| {
            let i = zip_member_index(ar, inner)?;
            let mut m = ar.by_index(i)?;
            if m.size() > MAX_IN_MEMORY {
                bail!("member too large to read into memory");
            }
            let mut buf = Vec::with_capacity(m.size() as usize);
            m.read_to_end(&mut buf)?;
            Ok(buf)
        });
    }
    Ok(std::fs::read(root.join(path))?)
}

/// Stream a file through `f` in chunks (for hashing very large files).
pub fn stream(root: &Path, path: &str, mut f: impl FnMut(&[u8])) -> Result<()> {
    let mut buf = vec![0u8; 1 << 20];
    let mut go = |r: &mut dyn Read| -> Result<()> {
        loop {
            let n = r.read(&mut buf)?;
            if n == 0 {
                return Ok(());
            }
            f(&buf[..n]);
        }
    };
    if let Some((zip, inner)) = split_archive(path) {
        let zp = root.join(zip);
        return with_zip(&zp, |ar| {
            let i = zip_member_index(ar, inner)?;
            let mut m = ar.by_index(i)?;
            go(&mut m)
        });
    }
    let mut file = File::open(root.join(path))?;
    go(&mut file)
}

/// Copy a file (possibly from inside a ZIP) to `dest`.
pub fn copy_to(root: &Path, path: &str, dest: &Path) -> Result<u64> {
    if let Some(parent) = dest.parent() {
        std::fs::create_dir_all(parent)?;
    }
    if split_archive(path).is_none() {
        return Ok(std::fs::copy(root.join(path), dest)?);
    }
    let mut out = std::io::BufWriter::new(File::create(dest)?);
    let mut n = 0u64;
    let mut err = None;
    stream(root, path, |chunk| {
        if err.is_none() {
            if let Err(e) = std::io::Write::write_all(&mut out, chunk) {
                err = Some(e);
            }
            n += chunk.len() as u64;
        }
    })?;
    if let Some(e) = err {
        return Err(e.into());
    }
    std::io::Write::flush(&mut out)?;
    Ok(n)
}

/// The files of one pack, for resolving references between them (a model's textures).
#[derive(Default)]
pub struct PackFiles {
    by_path: HashMap<String, String>,
    by_name: HashMap<String, Vec<String>>,
}

impl PackFiles {
    pub fn new<'a>(paths: impl IntoIterator<Item = &'a str>) -> Self {
        let mut pf = PackFiles::default();
        for p in paths {
            pf.by_path.insert(p.to_lowercase(), p.to_string());
            let name = p.rsplit('/').next().unwrap_or(p).to_lowercase();
            pf.by_name.entry(name).or_default().push(p.to_string());
        }
        pf
    }

    /// Resolve `reference` as written inside the file at `from`. Tries the path relative to the
    /// referring file, then the file name anywhere in the pack (closest path wins).
    pub fn resolve(&self, from: &str, reference: &str) -> Option<String> {
        let r = reference.replace('\\', "/");
        let r = r.trim();
        let r = r.strip_prefix("file://").unwrap_or(r);
        let r = percent_decode(r);
        let absolute = r.starts_with('/') || r.as_bytes().get(1) == Some(&b':');
        if !absolute {
            let base = crate::packs::parent_of(from);
            let joined = normalize(&format!("{base}/{r}"));
            if let Some(p) = self.by_path.get(&joined.to_lowercase()) {
                return Some(p.clone());
            }
        }
        let name = r.rsplit('/').next()?.to_lowercase();
        let cands = self.by_name.get(&name)?;
        let base = crate::packs::parent_of(from);
        cands.iter().max_by_key(|c| common_prefix(c, base)).cloned()
    }
}

fn common_prefix(a: &str, b: &str) -> usize {
    a.bytes().zip(b.bytes()).take_while(|(x, y)| x == y).count()
}

fn percent_decode(s: &str) -> String {
    if !s.contains('%') {
        return s.to_string();
    }
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%'
            && i + 2 < b.len()
            && let (Some(h), Some(l)) = (
                (b[i + 1] as char).to_digit(16),
                (b[i + 2] as char).to_digit(16),
            )
        {
            out.push((h * 16 + l) as u8);
            i += 3;
            continue;
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

/// Collapse `.` and `..` segments. Keeps the archive separator intact.
pub fn normalize(p: &str) -> String {
    let mut out: Vec<&str> = Vec::new();
    for seg in p.split('/') {
        match seg {
            "" | "." => {}
            ".." => {
                // Never climb out of an archive.
                if out.last().is_some_and(|l| !l.ends_with('!')) {
                    out.pop();
                }
            }
            s => out.push(s),
        }
    }
    out.join("/")
}

/// Resolves a model's references against its pack, reading from disk or ZIP.
pub struct PackResolver<'a> {
    pub root: &'a Path,
    pub from: &'a str,
    pub files: &'a PackFiles,
}

impl autoasset_render::Resolver for PackResolver<'_> {
    fn read(&self, rel: &str) -> Option<Vec<u8>> {
        let p = self.files.resolve(self.from, rel)?;
        read(self.root, &p).ok()
    }
    fn exists(&self, rel: &str) -> bool {
        self.files.resolve(self.from, rel).is_some()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn resolves() {
        let pf = PackFiles::new([
            "p/FBX/Tree.fbx",
            "p/Textures/bark.png",
            "p/x.zip!/m/a.obj",
            "p/x.zip!/m/a.mtl",
        ]);
        assert_eq!(
            pf.resolve("p/FBX/Tree.fbx", "../Textures/bark.png")
                .as_deref(),
            Some("p/Textures/bark.png")
        );
        assert_eq!(
            pf.resolve("p/FBX/Tree.fbx", "C:\\Users\\x\\bark.png")
                .as_deref(),
            Some("p/Textures/bark.png")
        );
        assert_eq!(
            pf.resolve("p/x.zip!/m/a.obj", "a.mtl").as_deref(),
            Some("p/x.zip!/m/a.mtl")
        );
        assert_eq!(normalize("a/b.zip!/../c"), "a/b.zip!/c");
    }
}
