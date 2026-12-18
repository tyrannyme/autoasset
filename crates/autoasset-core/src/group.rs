//! Grouping a pack's files into assets.
//!
//! An asset is one thing a person would pick: a model shipped as FBX, OBJ and GLB; a sound in
//! WAV and OGG; the frames of one animation; one font family. Files group when they share a kind,
//! a folder path (ignoring format and size folders like `FBX/` or `Double size/`) and a name
//! (ignoring frame numbers for images and sounds, and weights for fonts).

use crate::classify::{self, Kind};
use std::collections::BTreeMap;

pub struct Member<'a> {
    /// Path relative to the pack root.
    pub rel: &'a str,
    pub kind: Kind,
    pub ext: &'a str,
    pub hash: [u8; 32],
}

#[derive(Debug)]
pub struct Group {
    pub name: String,
    pub kind: Kind,
    /// Indices into the input, primary first.
    pub members: Vec<usize>,
}

const FONT_STYLES: &[&str] = &[
    "regular",
    "bold",
    "italic",
    "oblique",
    "light",
    "medium",
    "thin",
    "black",
    "heavy",
    "semibold",
    "extrabold",
    "extralight",
    "ultralight",
    "ultrabold",
    "demibold",
    "book",
    "condensed",
    "expanded",
    "narrow",
    "wide",
    "bolditalic",
    "lightitalic",
    "mediumitalic",
    "semibolditalic",
    "blackitalic",
    "thinitalic",
    "extrabolditalic",
    "extralightitalic",
    "mono",
    "outline",
    "shadow",
];

fn strip_trailing_number(s: &str) -> &str {
    let t = s.trim_end_matches(|c: char| c.is_ascii_digit());
    if t.len() == s.len() {
        // `name (3)` style.
        if let Some(t2) = s.strip_suffix(')')
            && let Some(i) = t2.rfind('(')
            && t2[i + 1..].chars().all(|c| c.is_ascii_digit())
            && i + 1 < t2.len()
        {
            return t2[..i].trim_end_matches([' ', '_', '-', '.']);
        }
        return s;
    }
    if t.is_empty() {
        return s;
    }
    t.trim_end_matches([' ', '_', '-', '.', '#'])
}

fn stem_key(kind: Kind, stem: &str) -> String {
    let lower = stem.to_lowercase();
    match kind {
        Kind::Image | Kind::Audio | Kind::Video => {
            let s = strip_trailing_number(&lower);
            if s.is_empty() { lower } else { s.to_string() }
        }
        Kind::Font => {
            let mut parts: Vec<&str> = lower.split(['-', '_', ' ']).collect();
            while parts.len() > 1 && parts.last().is_some_and(|p| FONT_STYLES.contains(p)) {
                parts.pop();
            }
            let mut s = parts.join("-");
            for st in FONT_STYLES {
                if let Some(t) = s.strip_suffix(st)
                    && t.len() > 2
                {
                    s = t.trim_end_matches(['-', '_', ' ']).to_string();
                    break;
                }
            }
            s
        }
        _ => lower,
    }
}

fn dir_key(rel: &str) -> String {
    let dir = crate::packs::parent_of(rel);
    dir.split('/')
        .filter(|s| !s.is_empty() && !classify::is_role_dir(s.trim_end_matches('!')))
        .map(|s| s.to_lowercase())
        .collect::<Vec<_>>()
        .join("/")
}

/// Turn a file stem into a readable name: split words, keep it short.
/// File names that say nothing about the asset (`model.glb`, `scene.gltf`, `Untitled.png`).
fn is_generic_stem(stem: &str) -> bool {
    let l = stem.to_lowercase();
    let l = l.trim_end_matches(|c: char| c.is_ascii_digit() || matches!(c, '-' | '_' | ' ' | '.'));
    matches!(
        l,
        "model"
            | "mesh"
            | "scene"
            | "untitled"
            | "object"
            | "export"
            | "exported"
            | "asset"
            | "main"
            | "file"
            | "output"
            | "result"
            | "final"
            | "image"
            | "img"
            | "sprite"
            | "sound"
            | "audio"
            | "track"
            | "texture"
            | "tex"
            | "default"
            | "new"
    )
}

pub fn pretty(stem: &str) -> String {
    let mut out = String::with_capacity(stem.len() + 4);
    let mut prev: Option<char> = None;
    for c in stem.chars() {
        let c2 = if matches!(c, '_' | '-' | '.') { ' ' } else { c };
        if let Some(p) = prev
            && ((p.is_lowercase() && c2.is_uppercase())
                || (p.is_alphabetic() && c2.is_ascii_digit() && false))
        {
            out.push(' ');
        }
        out.push(c2);
        prev = Some(c2);
    }
    let s = out.split_whitespace().collect::<Vec<_>>().join(" ");
    let mut chars = s.chars();
    match chars.next() {
        Some(f) => f.to_uppercase().collect::<String>() + chars.as_str(),
        None => s,
    }
}

/// Split names and paths into search words: `buttonLong_blue` -> `button long blue`.
pub fn words(s: &str) -> String {
    pretty(&s.replace(['/', '!', '(', ')', '[', ']', ',', '+'], " ")).to_lowercase()
}

pub fn group(members: &[Member<'_>]) -> Vec<Group> {
    let mut map: BTreeMap<(Kind, String, String), Vec<usize>> = BTreeMap::new();
    for (i, m) in members.iter().enumerate() {
        let name = m.rel.rsplit('/').next().unwrap_or(m.rel);
        let stem = classify::stem_of(name);
        map.entry((m.kind, dir_key(m.rel), stem_key(m.kind, stem)))
            .or_default()
            .push(i);
    }
    let mut out = Vec::with_capacity(map.len());
    for ((kind, dk, sk), mut idx) in map {
        // Primary: preferred format, then file name, then content. Never the folder, so copies in
        // different folder layouts pick the same primary and get the same ID.
        idx.sort_by(|&a, &b| {
            let (ma, mb) = (&members[a], &members[b]);
            let na = ma.rel.rsplit('/').next().unwrap_or(ma.rel).to_lowercase();
            let nb = mb.rel.rsplit('/').next().unwrap_or(mb.rel).to_lowercase();
            (classify::format_rank(ma.ext), natural_key(&na), ma.hash).cmp(&(
                classify::format_rank(mb.ext),
                natural_key(&nb),
                mb.hash,
            ))
        });
        let first = &members[idx[0]];
        let first_stem = classify::stem_of(first.rel.rsplit('/').next().unwrap_or(first.rel));
        let base = match kind {
            Kind::Image | Kind::Audio | Kind::Video | Kind::Font if idx.len() > 1 => sk.clone(),
            _ => first_stem.to_string(),
        };
        let mut name = pretty(&base);
        if is_generic_stem(&base)
            && let Some(d) = dk.rsplit('/').next().filter(|d| !d.is_empty())
        {
            // `301-wooden-barrel/model.glb`: the folder is the name.
            let d = d.trim_start_matches(|c: char| {
                c.is_ascii_digit() || matches!(c, '-' | '_' | ' ' | '.')
            });
            if !d.is_empty() {
                name = pretty(d);
            }
        } else if name.chars().filter(|c| c.is_alphabetic()).count() < 3 {
            // Unnamed frames or tiles (`0001.png`): name them after their folder.
            if let Some(d) = dk.rsplit('/').next().filter(|d| !d.is_empty()) {
                name = format!("{} {}", pretty(d), name).trim().to_string();
            }
        }
        out.push(Group {
            name,
            kind,
            members: idx,
        });
    }
    out
}

/// Sort key that orders `frame2` before `frame10`.
fn natural_key(s: &str) -> Vec<(u64, String)> {
    let mut out = Vec::new();
    let mut num = String::new();
    let mut txt = String::new();
    for c in s.chars() {
        if c.is_ascii_digit() {
            if !txt.is_empty() {
                out.push((0, std::mem::take(&mut txt)));
            }
            num.push(c);
        } else {
            if !num.is_empty() {
                out.push((num.parse().unwrap_or(u64::MAX), String::new()));
                num.clear();
            }
            txt.push(c);
        }
    }
    if !num.is_empty() {
        out.push((num.parse().unwrap_or(u64::MAX), String::new()));
    }
    if !txt.is_empty() {
        out.push((0, txt));
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    fn m(rel: &str) -> Member<'_> {
        let name = rel.rsplit('/').next().unwrap();
        let ext = name.rsplit('.').next().unwrap();
        Member {
            rel,
            kind: classify::kind_of_ext(ext),
            ext,
            hash: *blake3::hash(rel.as_bytes()).as_bytes(),
        }
    }
    #[test]
    fn groups_variants() {
        let ms = [
            m("FBX/Tree_1.fbx"),
            m("OBJ/Tree_1.obj"),
            m("glTF/Tree_1.gltf"),
            m("FBX/Tree_2.fbx"),
            m("Sprites/knight_walk_01.png"),
            m("Sprites/knight_walk_02.png"),
            m("Sprites/knight_walk_10.png"),
            m("Audio/hit1.wav"),
            m("Audio/hit1.ogg"),
            m("Audio/hit2.ogg"),
            m("Fonts/Kenney-Bold.ttf"),
            m("Fonts/Kenney-Regular.ttf"),
            m("Tiles/0001.png"),
            m("Tiles/0002.png"),
        ];
        let g = group(&ms);
        let names: Vec<(&str, usize)> = g
            .iter()
            .map(|g| (g.name.as_str(), g.members.len()))
            .collect();
        assert!(names.contains(&("Tree 1", 3)), "{names:?}");
        assert!(names.contains(&("Tree 2", 1)));
        assert!(names.contains(&("Knight walk", 3)));
        assert!(names.contains(&("Hit", 3)));
        assert!(names.contains(&("Kenney", 2)));
        let tree = g.iter().find(|g| g.name == "Tree 1").unwrap();
        assert_eq!(ms[tree.members[0]].ext, "gltf");
        let kn = g.iter().find(|g| g.name == "Knight walk").unwrap();
        assert_eq!(ms[kn.members[0]].rel, "Sprites/knight_walk_01.png");
        assert_eq!(pretty("buttonLong_blue"), "Button Long blue");
        assert_eq!(words("PNG/buttonLong_blue"), "png button long blue");
    }
}

#[cfg(test)]
mod generic_name_tests {
    use super::*;
    #[test]
    fn generic_file_names_take_the_folder_name() {
        let h = [1u8; 32];
        let ms = [Member {
            rel: "selected/301-wooden-barrel/model.glb",
            kind: Kind::Model,
            ext: "glb",
            hash: h,
        }];
        let g = group(&ms);
        assert_eq!(g[0].name, "Wooden barrel");
    }
}
