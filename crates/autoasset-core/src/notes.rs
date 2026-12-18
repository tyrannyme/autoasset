//! The annotation layer. Descriptions, tags and license calls live here, apart from what the
//! indexer found, each marked with who wrote it (`ai` or `user`) and revertible. The newest
//! row that is not reverted wins.

use crate::index::{write_asset_fts, write_pack_fts};
use anyhow::{Result, bail};
use rusqlite::{Connection, OptionalExtension, params};

pub const FIELDS: &[&str] = &["description", "tags", "license"];

/// `a:<id>` or `p:<id>` for an existing asset or pack.
pub fn target_for(c: &Connection, id: &str) -> Result<String> {
    match crate::query::resolve_id(c, id)? {
        Some("asset") => Ok(format!("a:{id}")),
        Some("pack") => Ok(format!("p:{id}")),
        _ => bail!("no asset or pack with id {id}"),
    }
}

/// Normalise tags: a JSON array or a comma-separated list, lowercased and deduplicated.
pub fn normalize_tags(value: &str) -> String {
    let list: Vec<String> = serde_json::from_str::<Vec<String>>(value)
        .unwrap_or_else(|_| value.split(',').map(|s| s.to_string()).collect());
    let mut out: Vec<String> = Vec::new();
    for t in list {
        let t = t.trim().to_lowercase();
        if !t.is_empty() && !out.contains(&t) {
            out.push(t);
        }
    }
    serde_json::to_string(&out).unwrap_or_else(|_| "[]".into())
}

pub fn annotate(
    c: &mut Connection,
    id: &str,
    field: &str,
    value: &str,
    origin: &str,
    author: Option<&str>,
) -> Result<i64> {
    if !FIELDS.contains(&field) {
        bail!("field must be one of {FIELDS:?}");
    }
    if !matches!(origin, "ai" | "user") {
        bail!("origin must be ai or user");
    }
    let target = target_for(c, id)?;
    let value = if field == "tags" {
        normalize_tags(value)
    } else {
        value.trim().to_string()
    };
    if value.is_empty() {
        bail!("empty value; use revert to remove a note");
    }
    let tx = c.transaction()?;
    tx.execute(
        "INSERT INTO notes(target, field, value, origin, author, created_at) VALUES(?1,?2,?3,?4,?5,?6)",
        params![target, field, value, origin, author, crate::db::now()],
    )?;
    let note = tx.last_insert_rowid();
    refresh(&tx, &target)?;
    tx.commit()?;
    Ok(note)
}

/// Revert one note; the previous value (if any) becomes current again.
pub fn revert(c: &mut Connection, note: i64) -> Result<String> {
    let tx = c.transaction()?;
    let target: Option<String> = tx
        .query_row(
            "SELECT target FROM notes WHERE id = ?1 AND reverted_at IS NULL",
            [note],
            |r| r.get(0),
        )
        .optional()?;
    let Some(target) = target else {
        bail!("no active note {note}")
    };
    tx.execute(
        "UPDATE notes SET reverted_at = ?2 WHERE id = ?1",
        params![note, crate::db::now()],
    )?;
    refresh(&tx, &target)?;
    tx.commit()?;
    Ok(target)
}

/// Revert every AI note on a target (or a field of it).
pub fn revert_ai(c: &mut Connection, id: &str, field: Option<&str>) -> Result<usize> {
    let target = target_for(c, id)?;
    let tx = c.transaction()?;
    let n = tx.execute(
        "UPDATE notes SET reverted_at = ?3 WHERE target = ?1 AND origin = 'ai' AND reverted_at IS NULL AND (?2 IS NULL OR field = ?2)",
        params![target, field, crate::db::now()],
    )?;
    refresh(&tx, &target)?;
    tx.commit()?;
    Ok(n)
}

fn refresh(c: &Connection, target: &str) -> Result<()> {
    let (kind, id) = target.split_at(2);
    if kind == "p:" {
        let lic: Option<String> = c
            .query_row(
                "SELECT value FROM notes WHERE target = ?1 AND field = 'license' AND reverted_at IS NULL ORDER BY id DESC LIMIT 1",
                [target],
                |r| r.get(0),
            )
            .optional()?;
        c.execute(
            "UPDATE packs SET license_note = ?2 WHERE id = ?1",
            params![id, lic],
        )?;
        write_pack_fts(c, id)?;
    } else {
        write_asset_fts(c, id, None)?;
    }
    Ok(())
}
