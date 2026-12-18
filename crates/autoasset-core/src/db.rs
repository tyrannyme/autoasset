//! The catalog: one SQLite database with FTS5, plus a second database for thumbnails.

use anyhow::{Context, Result};
use rusqlite::Connection;
use std::path::{Path, PathBuf};

pub const SCHEMA_VERSION: i64 = 1;

const SCHEMA: &str = r#"
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);

CREATE TABLE IF NOT EXISTS sources(
  id INTEGER PRIMARY KEY,
  path TEXT NOT NULL UNIQUE,
  exclude TEXT NOT NULL DEFAULT '[]',
  added_at INTEGER NOT NULL,
  scanned_at INTEGER
);

-- Every place a file lives: on disk, or inside a ZIP (`dir/pack.zip!/inner/file.png`).
CREATE TABLE IF NOT EXISTS files(
  id INTEGER PRIMARY KEY,
  source_id INTEGER NOT NULL,
  path TEXT NOT NULL,
  size INTEGER NOT NULL,
  mtime INTEGER NOT NULL,
  hash BLOB,
  kind TEXT NOT NULL,
  ext TEXT NOT NULL,
  role TEXT NOT NULL,
  pack_id TEXT,
  error TEXT,
  UNIQUE(source_id, path)
);
CREATE INDEX IF NOT EXISTS files_hash ON files(hash);
CREATE INDEX IF NOT EXISTS files_pack ON files(pack_id);

-- Facts about content, shared by every copy of it.
CREATE TABLE IF NOT EXISTS blobs(
  hash BLOB PRIMARY KEY,
  size INTEGER NOT NULL,
  kind TEXT NOT NULL,
  ext TEXT NOT NULL,
  width INTEGER, height INTEGER,
  duration REAL, sample_rate INTEGER, channels INTEGER,
  triangles INTEGER, vertices INTEGER, materials INTEGER, meshes INTEGER, animations INTEGER, bones INTEGER,
  info TEXT,
  -- 0 to do, 1 done, 2 failed, 3 no thumbnail for this kind
  thumb INTEGER NOT NULL DEFAULT 0
) WITHOUT ROWID;

CREATE TABLE IF NOT EXISTS packs(
  id TEXT PRIMARY KEY,
  name TEXT NOT NULL,
  -- 'pending' while its files are being read, 'ready' once its assets are written
  state TEXT NOT NULL,
  file_count INTEGER NOT NULL DEFAULT 0,
  bytes INTEGER NOT NULL DEFAULT 0,
  asset_count INTEGER NOT NULL DEFAULT 0,
  models INTEGER NOT NULL DEFAULT 0,
  images INTEGER NOT NULL DEFAULT 0,
  audio INTEGER NOT NULL DEFAULT 0,
  fonts INTEGER NOT NULL DEFAULT 0,
  videos INTEGER NOT NULL DEFAULT 0,
  license TEXT,
  license_file TEXT,
  license_excerpt TEXT,
  license_inherited INTEGER NOT NULL DEFAULT 0,
  -- the newest license call from the annotation layer, kept here so filters stay fast
  license_note TEXT,
  readme_file TEXT,
  origin_url TEXT,
  preview_hash BLOB,
  -- up to 8 asset ids for a contact sheet, JSON array
  sample_assets TEXT,
  added_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL
);

-- Where a pack lives. One pack can live in several places (a ZIP and its extracted folder).
CREATE TABLE IF NOT EXISTS pack_roots(
  pack_id TEXT NOT NULL,
  source_id INTEGER NOT NULL,
  root TEXT NOT NULL,
  loose INTEGER NOT NULL,
  PRIMARY KEY(source_id, root)
);
CREATE INDEX IF NOT EXISTS pack_roots_pack ON pack_roots(pack_id);

CREATE TABLE IF NOT EXISTS assets(
  n INTEGER PRIMARY KEY,
  id TEXT NOT NULL UNIQUE,
  name TEXT NOT NULL,
  kind TEXT NOT NULL,
  pack_id TEXT NOT NULL,
  primary_hash BLOB NOT NULL,
  thumb_hash BLOB,
  formats TEXT NOT NULL,
  variants INTEGER NOT NULL,
  file_count INTEGER NOT NULL,
  copies INTEGER NOT NULL DEFAULT 1,
  bytes INTEGER NOT NULL,
  width INTEGER, height INTEGER, duration REAL, triangles INTEGER, materials INTEGER,
  rel_path TEXT NOT NULL,
  added_at INTEGER NOT NULL,
  sort TEXT NOT NULL
);
CREATE INDEX IF NOT EXISTS assets_sort ON assets(sort);
CREATE INDEX IF NOT EXISTS assets_kind_sort ON assets(kind, sort);
CREATE INDEX IF NOT EXISTS assets_pack ON assets(pack_id, sort);
CREATE INDEX IF NOT EXISTS assets_added ON assets(added_at);

CREATE TABLE IF NOT EXISTS asset_files(
  asset_id TEXT NOT NULL,
  file_id INTEGER NOT NULL,
  PRIMARY KEY(asset_id, file_id)
) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS asset_files_file ON asset_files(file_id);

CREATE VIRTUAL TABLE IF NOT EXISTS assets_fts USING fts5(
  name, words, tags, description,
  tokenize = 'porter unicode61 remove_diacritics 2',
  content = '', contentless_delete = 1
);
CREATE VIRTUAL TABLE IF NOT EXISTS packs_fts USING fts5(
  pack_id UNINDEXED, name, words, tags, description,
  tokenize = 'porter unicode61 remove_diacritics 2'
);

-- The annotation layer: descriptions, tags and license calls written by AI or people.
-- The current value of (target, field) is the newest row that is not reverted.
CREATE TABLE IF NOT EXISTS notes(
  id INTEGER PRIMARY KEY,
  target TEXT NOT NULL,
  field TEXT NOT NULL,
  value TEXT NOT NULL,
  origin TEXT NOT NULL,
  author TEXT,
  created_at INTEGER NOT NULL,
  reverted_at INTEGER
);
CREATE INDEX IF NOT EXISTS notes_target ON notes(target, field, id);
"#;

const THUMB_SCHEMA: &str = r#"
CREATE TABLE IF NOT EXISTS thumbs(
  hash BLOB PRIMARY KEY,
  width INTEGER NOT NULL,
  height INTEGER NOT NULL,
  data BLOB NOT NULL
);
"#;

/// Where Autoasset keeps its catalog: `$AUTOASSET_HOME`, else `%LOCALAPPDATA%\autoasset` on
/// Windows, else `$XDG_DATA_HOME/autoasset`, else `~/.local/share/autoasset`.
pub fn default_home() -> PathBuf {
    if let Some(h) = std::env::var_os("AUTOASSET_HOME") {
        return PathBuf::from(h);
    }
    #[cfg(windows)]
    if let Some(x) = std::env::var_os("LOCALAPPDATA") {
        return PathBuf::from(x).join("autoasset");
    }
    if let Some(x) = std::env::var_os("XDG_DATA_HOME") {
        return PathBuf::from(x).join("autoasset");
    }
    let home = std::env::var_os("HOME")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."));
    home.join(".local/share/autoasset")
}

fn tune(c: &Connection, cache_kib: i64) -> Result<()> {
    c.execute_batch(&format!(
        "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA temp_store=MEMORY;
         PRAGMA cache_size=-{cache_kib}; PRAGMA busy_timeout=10000; PRAGMA foreign_keys=OFF;"
    ))?;
    Ok(())
}

pub fn open_catalog(home: &Path, cache_kib: i64) -> Result<Connection> {
    std::fs::create_dir_all(home).with_context(|| format!("creating {}", home.display()))?;
    let c = Connection::open(home.join("catalog.sqlite"))?;
    tune(&c, cache_kib)?;
    c.execute_batch(SCHEMA)?;
    c.execute(
        "INSERT OR IGNORE INTO meta(key, value) VALUES('schema_version', ?1)",
        [SCHEMA_VERSION.to_string()],
    )?;
    Ok(c)
}

pub fn open_thumbs(home: &Path, cache_kib: i64) -> Result<Connection> {
    std::fs::create_dir_all(home)?;
    let c = Connection::open(home.join("thumbs.sqlite"))?;
    tune(&c, cache_kib)?;
    c.execute_batch(THUMB_SCHEMA)?;
    Ok(c)
}

pub fn now() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}
