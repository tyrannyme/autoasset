//! What the app remembers between runs: shortlists and which packs were opened when.
//! It lives next to the catalog as `app.json`, and belongs to this machine's user, not to a
//! library: a shortlist can hold assets from several libraries once remote ones arrive.

use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::path::PathBuf;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ShortItem {
    pub asset: String,
    pub name: String,
    pub pack: String,
    pub kind: String,
    pub thumb: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Shortlist {
    pub name: String,
    /// The game's asset folder, where "Copy all" puts the files.
    pub dest: Option<PathBuf>,
    pub items: Vec<ShortItem>,
}

#[derive(Debug, Default, Serialize, Deserialize)]
#[serde(default)]
pub struct AppState {
    pub shortlists: Vec<Shortlist>,
    /// Pack ID to the last time it was opened (Unix seconds).
    pub opened: HashMap<String, i64>,
    #[serde(skip)]
    path: PathBuf,
}

impl AppState {
    pub fn load(path: PathBuf) -> Self {
        let mut s: AppState = std::fs::read(&path)
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default();
        s.path = path;
        s
    }

    pub fn save(&self) {
        let Ok(json) = serde_json::to_vec_pretty(self) else {
            return;
        };
        let tmp = self.path.with_extension("json.tmp");
        if std::fs::write(&tmp, json).is_ok() {
            let _ = std::fs::rename(&tmp, &self.path);
        }
    }

    pub fn mark_opened(&mut self, pack: &str) {
        self.opened
            .insert(pack.to_string(), autoasset_core::db::now());
        self.save();
    }

    pub fn add(&mut self, list: usize, item: ShortItem) -> bool {
        let Some(l) = self.shortlists.get_mut(list) else {
            return false;
        };
        if l.items.iter().any(|i| i.asset == item.asset) {
            return false;
        }
        l.items.push(item);
        self.save();
        true
    }

    pub fn remove(&mut self, list: usize, asset: &str) {
        if let Some(l) = self.shortlists.get_mut(list) {
            l.items.retain(|i| i.asset != asset);
            self.save();
        }
    }

    pub fn new_list(&mut self, name: String) -> usize {
        self.shortlists.push(Shortlist {
            name,
            dest: None,
            items: Vec::new(),
        });
        self.save();
        self.shortlists.len() - 1
    }
}
