//! Dragging an asset out of the window as real files.
//!
//! The files offered are copies in a cache folder, never the library's own: drop targets may
//! move what they're given (a file manager does on Shift), and library folders are read-only.
//! The copy is made by `materialize`, so a model arrives with its textures and an OBJ with its
//! `.mtl`. Selecting an asset stages it in the background; a drag that beats the copy waits for it.

use crate::library::{self, AssetSummary};
use crate::theme;
use gpui_kit::*;
use parking_lot::Mutex;
use std::collections::HashMap;
use std::path::PathBuf;
use std::sync::{Arc, LazyLock};

#[derive(Clone)]
pub struct Item {
    pub id: String,
    pub name: SharedString,
}

impl Item {
    pub fn of(a: &AssetSummary) -> Item {
        Item {
            id: a.id.clone(),
            name: a.name.clone().into(),
        }
    }
}

/// What follows the pointer inside the window.
pub struct Ghost(pub SharedString);

impl Render for Ghost {
    fn render(&mut self, _: &mut Window, _: &mut Context<Self>) -> impl IntoElement {
        div()
            .px(px(10.))
            .py(px(6.))
            .rounded(px(6.))
            .bg(theme::raise())
            .border_1()
            .border_color(theme::line())
            .text_size(px(12.))
            .text_color(theme::text())
            .child(self.0.clone())
    }
}

/// Per asset, the top-level entries of its staged folder (main file first) and whether each is
/// a folder. Dragging those keeps relative paths intact: `tree.glb` beside `Textures/`.
type Staged = Arc<Vec<(PathBuf, bool)>>;

static STAGED: LazyLock<Mutex<HashMap<String, Staged>>> = LazyLock::new(Default::default);

pub fn cache_dir() -> PathBuf {
    let base = std::env::var_os("XDG_CACHE_HOME")
        .map(PathBuf::from)
        .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".cache")))
        .unwrap_or_else(std::env::temp_dir);
    base.join("autoasset").join("drag")
}

/// Forget earlier sessions' copies.
pub fn clear_cache() {
    let _ = std::fs::remove_dir_all(cache_dir());
}

fn stage_now(lib: &dyn library::Library, id: &str) -> Option<Staged> {
    if let Some(p) = STAGED.lock().get(id) {
        return Some(p.clone());
    }
    let dest = cache_dir().join(id);
    let files = lib.materialize(id, &dest).ok()?;
    let main = files
        .first()?
        .strip_prefix(&dest)
        .ok()?
        .components()
        .next()?
        .as_os_str()
        .to_owned();
    let mut top: Vec<(PathBuf, bool)> = std::fs::read_dir(&dest)
        .ok()?
        .filter_map(|e| e.ok())
        .map(|e| (e.path(), e.file_type().is_ok_and(|t| t.is_dir())))
        .collect();
    top.sort_by_key(|(p, _)| p.file_name() != Some(main.as_os_str()));
    let top = Arc::new(top);
    STAGED.lock().insert(id.to_string(), top.clone());
    Some(top)
}

/// Copy the asset's files into the cache ahead of a drag.
pub fn stage(id: &str, cx: &mut App) {
    if STAGED.lock().contains_key(id) {
        return;
    }
    let lib = library::global(cx);
    let id = id.to_string();
    cx.background_executor()
        .spawn(async move {
            stage_now(&*lib, &id);
        })
        .detach();
}

/// The files a drag leaving the window carries: the main file first, then what it needs.
pub fn payload(item: &Item, cx: &mut App) -> Option<ExternalDragPayload> {
    let lib = library::global(cx);
    let files = stage_now(&*lib, &item.id)?;
    if files.is_empty() {
        return None;
    }
    Some(ExternalDragPayload::Files(FileDragPaths::new(
        files.iter().cloned(),
    )))
}
