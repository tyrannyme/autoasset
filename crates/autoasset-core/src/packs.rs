//! Finding packs in a folder tree.
//!
//! A pack is the folder (or ZIP) a creator shipped: it keeps its license, readme and origin files
//! with it. Discovery walks the tree from the source root down. A folder is a *pack* when it
//! organises files by format or role (`FBX/`, `PNG/`, `Textures/`), carries its own license, or
//! holds asset files directly; otherwise it is a *collection* and each child is looked at in turn.
//! ZIP archives are folders here: `pack.zip!` holds the archive's members.

use crate::classify::{self, Kind};
use crate::ids::PackIdBuilder;
use crate::walk::Entry;
use std::collections::HashMap;

#[derive(Debug, Default)]
pub struct Dir {
    pub path: String,
    pub name: String,
    pub parent: Option<usize>,
    pub dirs: Vec<usize>,
    pub files: Vec<usize>,
    direct_assets: u32,
    has_license: bool,
    has_readme: bool,
    has_preview: bool,
    subtree_assets: u64,
    license_dirs_below: u32,
    /// Folders at or below this one with a license, readme or preview image.
    marker_dirs: u32,
}

impl Dir {
    fn is_archive(&self) -> bool {
        self.name.ends_with(".zip!")
    }
    fn in_archive(&self) -> bool {
        self.path.contains("!/") || self.is_archive()
    }
}

pub struct Tree {
    pub dirs: Vec<Dir>,
    /// The library folder's own name, for a pack that is the whole library folder (someone added
    /// one pack's folder).
    pub root_name: String,
}

pub fn parent_of(path: &str) -> &str {
    match path.rfind('/') {
        Some(i) => &path[..i],
        None => "",
    }
}

/// Map a file path to its directory key; archive members hang under `pack.zip!`.
fn dir_key(path: &str) -> String {
    parent_of(path).to_string()
}

impl Tree {
    pub fn build(entries: &[Entry]) -> Tree {
        let mut dirs = vec![Dir {
            path: String::new(),
            ..Default::default()
        }];
        let mut index: HashMap<String, usize> = HashMap::new();
        index.insert(String::new(), 0);

        fn ensure(dirs: &mut Vec<Dir>, index: &mut HashMap<String, usize>, path: &str) -> usize {
            if let Some(&i) = index.get(path) {
                return i;
            }
            let parent = ensure(dirs, index, parent_of(path));
            let i = dirs.len();
            let name = path.rsplit('/').next().unwrap_or(path).to_string();
            dirs.push(Dir {
                path: path.to_string(),
                name,
                parent: Some(parent),
                ..Default::default()
            });
            dirs[parent].dirs.push(i);
            index.insert(path.to_string(), i);
            i
        }

        for (fi, e) in entries.iter().enumerate() {
            let dk = dir_key(&e.path);
            let d = ensure(&mut dirs, &mut index, &dk);
            dirs[d].files.push(fi);
            let name = e.name();
            let kind = classify::kind_of_ext(&classify::ext_of(name));
            if kind.is_asset() {
                dirs[d].direct_assets += 1;
                if kind == Kind::Image && classify::preview_score(name) > 0 {
                    dirs[d].has_preview = true;
                }
            } else if kind == Kind::Doc {
                if classify::is_license_name(name) {
                    dirs[d].has_license = true;
                } else if classify::is_readme_name(name) {
                    dirs[d].has_readme = true;
                }
            }
        }
        // Bottom-up aggregates: children always come after parents in `dirs`.
        for i in (1..dirs.len()).rev() {
            let p = dirs[i].parent.unwrap();
            let sub = dirs[i].subtree_assets + dirs[i].direct_assets as u64;
            dirs[i].subtree_assets = sub;
            dirs[p].subtree_assets += sub;
            let lic = dirs[i].license_dirs_below + dirs[i].has_license as u32;
            dirs[p].license_dirs_below += lic;
            let m = &dirs[i];
            let mk = m.marker_dirs + (m.has_license || m.has_readme || m.has_preview) as u32;
            dirs[i].marker_dirs = mk;
            dirs[p].marker_dirs += mk;
        }
        let root_direct = dirs[0].direct_assets as u64;
        dirs[0].subtree_assets += root_direct;
        Tree {
            dirs,
            root_name: String::new(),
        }
    }
}

#[derive(Debug, Clone, serde::Serialize)]
pub struct PackDraft {
    pub id: String,
    pub name: String,
    /// Root folder, relative to the source; archive roots end in `.zip!` (or `.zip!/inner`).
    pub root: String,
    /// The folder the pack's relative paths start from: `root` after a chain of single folders
    /// (a ZIP's top folder), so a ZIP and its extracted folder give the same paths.
    pub base: String,
    /// True when the pack holds only the files directly in `root` (loose files in a collection).
    pub loose: bool,
    /// Entry indices.
    pub files: Vec<usize>,
    /// Nearest ancestor collection folders that have license or readme files, for inherited evidence.
    pub inherited_docs: Vec<usize>,
    /// Name candidates: outer folder, root, inner single folder.
    #[serde(skip)]
    pub names: Vec<String>,
}

fn name_hint(name: &str) -> bool {
    let l = name.to_ascii_lowercase();
    l.ends_with(".zip!")
        || [
            "pack",
            "kit",
            "bundle",
            "collection",
            "vol",
            "megakit",
            "assets",
        ]
        .iter()
        .any(|k| l.contains(k))
        || l.contains('[') && l.chars().filter(|c| c.is_ascii_digit()).count() >= 4
        || l.split(|c: char| !c.is_ascii_alphanumeric()).any(|w| {
            (w.len() == 4
                && (w.starts_with("19") || w.starts_with("20"))
                && w.chars().all(|c| c.is_ascii_digit()))
                || (w.starts_with('v') && w.len() > 1 && w[1..].chars().all(|c| c.is_ascii_digit()))
        })
}

/// A child that looks like a pack (or a collection of packs) of its own.
fn strong(t: &Tree, k: usize) -> bool {
    let kd = &t.dirs[k];
    kd.is_archive() || kd.marker_dirs > 0 || (!kd.in_archive() && name_hint(&kd.name))
}

fn is_pack(t: &Tree, d: usize) -> bool {
    let dir = &t.dirs[d];
    let kids: Vec<usize> = dir
        .dirs
        .iter()
        .copied()
        .filter(|&k| t.dirs[k].subtree_assets > 0)
        .collect();
    if kids.is_empty() {
        return true;
    }
    // The library folder itself is a pack only when it carries a pack's own license or preview
    // (someone added one pack's folder); a whole library with a stray `Textures` folder is not.
    if d == 0 && !(dir.has_license || dir.has_preview) {
        return false;
    }
    // A format or role folder (`FBX`, `Sprites`, `Files`…) marks a pack, unless that folder
    // holds a bundle of packs.
    if kids
        .iter()
        .any(|&k| classify::is_role_dir(&t.dirs[k].name) && !holds_packs(t, k))
    {
        return true;
    }
    if dir.has_license && dir.license_dirs_below < 2 {
        return true;
    }
    let strong = kids.iter().filter(|&&k| strong(t, k)).count();
    if kids.len() == 1 && dir.direct_assets == 0 {
        return strong == 0;
    }
    if dir.direct_assets > 0 {
        // Loose files next to packs: the folder is a collection with a loose-files pack.
        return strong < 2;
    }
    // A collection when most children look like packs; otherwise its children are categories.
    !(strong >= 2 && strong * 2 >= kids.len())
}

/// A bundle's `files/` folder: many children that each carry their own license. One product
/// with a few licensed uploads or extras (engine versions, bonus packs) stays one pack.
fn holds_packs(t: &Tree, d: usize) -> bool {
    t.dirs[d]
        .dirs
        .iter()
        .filter(|&&k| t.dirs[k].has_license || t.dirs[k].license_dirs_below > 0)
        .count()
        >= 8
}

fn is_generic_name(name: &str) -> bool {
    let l = name.to_ascii_lowercase();
    classify::is_role_dir(&l)
        || l.starts_with("resource")
        || l.trim_start_matches('v')
            .chars()
            .all(|c| c.is_ascii_digit() || c == '.')
        || matches!(
            l.as_str(),
            "package" | "release" | "final" | "unitypackage" | "main" | "new folder"
        )
}

/// The most readable non-generic name: `MOBA Character - Voice Pack` over `mobacharacter_voicepack`.
fn best_name(names: &[String]) -> String {
    let score = |n: &str| {
        let mut s = 0;
        if is_generic_name(n) {
            s -= 10;
        }
        if n.contains(' ') {
            s += 2;
        }
        if n.chars().any(|c| c.is_uppercase()) {
            s += 1;
        }
        if !n.contains('_') {
            s += 1;
        }
        s
    };
    let mut best = names.first().cloned().unwrap_or_default();
    for n in names.iter().skip(1) {
        if score(n) > score(&best) {
            best = n.clone();
        }
    }
    best
}

/// A download slug made readable for display: `kaykit-dungeon-pack-df512c9c2b1a40` becomes
/// `Kaykit Dungeon Pack`, `brontes-rpg-amp-mmo-game-interface` becomes `Brontes RPG & MMO Game
/// Interface`. Names that already have spaces are kept as they are. Display only: pack IDs are
/// built from the raw folder names.
pub fn readable(name: &str) -> String {
    if name.contains(' ') || !name.contains(['-', '_']) {
        return name.to_string();
    }
    let mut tokens: Vec<&str> = name.split(['-', '_']).filter(|t| !t.is_empty()).collect();
    let is_hash = |t: &str| {
        t.len() >= 10
            && t.bytes().all(|b| b.is_ascii_hexdigit())
            && t.bytes().any(|b| b.is_ascii_digit())
            && t.bytes().any(|b| b.is_ascii_alphabetic())
    };
    if tokens.len() > 1 && tokens.last().is_some_and(|t| is_hash(t)) {
        tokens.pop();
    }
    if tokens.len() > 2 && tokens[0].eq_ignore_ascii_case(tokens[1]) {
        tokens.remove(0);
    }
    let keep_case = name.chars().any(|c| c.is_uppercase());
    let words: Vec<String> = tokens
        .iter()
        .enumerate()
        .map(|(i, t)| {
            let l = t.to_lowercase();
            if l == "amp" {
                return "&".to_string();
            }
            if keep_case {
                return t.to_string();
            }
            match l.as_str() {
                "ui" | "gui" | "rpg" | "mmo" | "mmorpg" | "sfx" | "fx" | "vfx" | "hd" | "2d"
                | "3d" | "fps" | "npc" | "pbr" | "ost" | "bgm" | "lowpoly" => {
                    if l == "lowpoly" {
                        "Lowpoly".into()
                    } else {
                        l.to_uppercase()
                    }
                }
                "and" | "of" | "the" | "in" | "a" | "an" | "for" | "with" | "to" | "on"
                    if i > 0 =>
                {
                    l
                }
                _ if l.starts_with('v')
                    && l.len() > 1
                    && l[1..].chars().all(|c| c.is_ascii_digit() || c == '.') =>
                {
                    l
                }
                _ => {
                    let mut c = l.chars();
                    c.next()
                        .map(|f| f.to_uppercase().collect::<String>() + c.as_str())
                        .unwrap_or_default()
                }
            }
        })
        .collect();
    let out = words.join(" ");
    if out.is_empty() {
        name.to_string()
    } else {
        out
    }
}

pub fn pack_display_name(root: &str) -> String {
    let mut segs: Vec<&str> = root.split('/').collect();
    let mut name = segs.pop().unwrap_or("").to_string();
    // A ZIP whose content sits in one top folder is named after the folder; a bare `x.zip!` after the ZIP.
    if let Some(n) = name.strip_suffix('!') {
        name = n.to_string();
    }
    for ext in [".zip", ".ZIP", ".Zip"] {
        if let Some(n) = name.strip_suffix(ext) {
            name = n.to_string();
        }
    }
    if name.is_empty() {
        name = "Library root".into();
    }
    name
}

/// Find packs. Every entry with an asset, doc or other role ends up in exactly one pack, except
/// files that sit directly in collection folders without being assets (collection readmes),
/// which are offered to packs below them as inherited evidence.
pub fn discover(t: &Tree, entries: &[Entry]) -> Vec<PackDraft> {
    let mut packs = Vec::new();
    // (dir, inherited docs, outer folder name when reached through a chain of single folders)
    let mut stack = vec![(0usize, Vec::<usize>::new(), None::<String>)];
    while let Some((d, inherited, outer)) = stack.pop() {
        let dir = &t.dirs[d];
        if dir.subtree_assets == 0 && d != 0 {
            continue;
        }
        if is_pack(t, d) {
            let mut files = Vec::new();
            collect_files(t, d, &mut files);
            let mut p = make_pack(t, entries, d, files, false, inherited);
            if let Some(o) = outer {
                p.names.insert(0, o);
            }
            p.name = readable(&best_name(&p.names));
            packs.push(p);
            continue;
        }
        let mut inh = inherited.clone();
        let doc_files: Vec<usize> = dir
            .files
            .iter()
            .copied()
            .filter(|&f| {
                // Only a collection's license and readme speak for the packs below it; any other
                // page that happens to sit there (notes, a shortlist) does not.
                let name = entries[f].name();
                classify::kind_of_ext(&classify::ext_of(name)) == Kind::Doc
                    && (classify::is_license_name(name) || classify::is_readme_name(name))
            })
            .collect();
        if dir.has_license || dir.has_readme {
            inh.splice(0..0, doc_files.iter().copied());
        }
        if dir.direct_assets > 0 {
            packs.push(make_pack(
                t,
                entries,
                d,
                dir.files.clone(),
                true,
                inherited.clone(),
            ));
        }
        let single = dir.direct_assets == 0
            && dir
                .dirs
                .iter()
                .filter(|&&k| t.dirs[k].subtree_assets > 0)
                .count()
                == 1;
        let outer_name = if single && d != 0 {
            Some(outer.unwrap_or_else(|| pack_display_name(&dir.path)))
        } else {
            None
        };
        for &k in dir.dirs.iter().rev() {
            stack.push((k, inh.clone(), outer_name.clone()));
        }
    }
    packs.sort_by(|a, b| a.root.cmp(&b.root));
    packs
}

fn collect_files(t: &Tree, d: usize, out: &mut Vec<usize>) {
    out.extend_from_slice(&t.dirs[d].files);
    for &k in &t.dirs[d].dirs {
        collect_files(t, k, out);
    }
}

fn make_pack(
    t: &Tree,
    entries: &[Entry],
    d: usize,
    mut files: Vec<usize>,
    loose: bool,
    inherited: Vec<usize>,
) -> PackDraft {
    let root = t.dirs[d].path.clone();
    let display = |p: &str| {
        if p.is_empty() && !t.root_name.is_empty() {
            t.root_name.clone()
        } else {
            pack_display_name(p)
        }
    };
    let mut name = readable(&display(&root));
    if loose && d != 0 {
        name = format!("{name} (loose files)");
    }
    files.sort_by(|&a, &b| entries[a].path.cmp(&entries[b].path));
    // Skip a chain of single folders (a ZIP's top folder) so a ZIP and its extracted folder match.
    let mut eff = d;
    while !loose && t.dirs[eff].files.is_empty() && t.dirs[eff].dirs.len() == 1 {
        eff = t.dirs[eff].dirs[0];
    }
    let rel_root = t.dirs[eff].path.clone();
    let mut idb = PackIdBuilder::new(&display(&rel_root));
    let mut rels: Vec<(String, u64)> = files
        .iter()
        .map(|&f| {
            let p = &entries[f].path;
            let rel = p
                .strip_prefix(&rel_root)
                .unwrap_or(p)
                .trim_start_matches('/');
            (rel.to_string(), entries[f].size)
        })
        .collect();
    rels.sort();
    for (r, s) in &rels {
        idb.file(r, *s);
    }
    let mut names = vec![name.clone()];
    if eff != d {
        names.push(display(&t.dirs[eff].path));
    }
    PackDraft {
        id: idb.finish(),
        name,
        root,
        base: rel_root,
        loose,
        files,
        inherited_docs: inherited,
        names,
    }
}

/// The path of a file relative to the base of whichever root of the pack holds it. A pack can
/// have several roots (a ZIP and the folder it was extracted to); `roots` pairs each root with
/// its base.
pub fn rel_in_roots<'a>(roots: &[(&str, &str)], path: &'a str) -> &'a str {
    roots
        .iter()
        .filter(|(root, _)| {
            root.is_empty()
                || path
                    .strip_prefix(root)
                    .is_some_and(|rest| rest.is_empty() || rest.starts_with('/'))
        })
        .max_by_key(|(root, _)| root.len())
        .map_or(path, |(_, base)| rel_in_pack(base, path))
}

/// The path of an entry relative to its pack root.
pub fn rel_in_pack<'a>(pack_root: &str, path: &'a str) -> &'a str {
    let rel = path.strip_prefix(pack_root).unwrap_or(path);
    rel.trim_start_matches('/')
}

#[cfg(test)]
mod tests {
    #[test]
    fn readable_names() {
        use super::readable;
        assert_eq!(
            readable("kaykit-dungeon-pack-df512c9c2b1a40"),
            "Kaykit Dungeon Pack"
        );
        assert_eq!(
            readable("brontes-rpg-amp-mmo-game-interface"),
            "Brontes RPG & MMO Game Interface"
        );
        assert_eq!(
            readable("60-rpg-spells-and-ability-icons"),
            "60 RPG Spells and Ability Icons"
        );
        assert_eq!(
            readable("gobkit-gobkit-free-animal-pack-2fcfeb25db6d70"),
            "Gobkit Free Animal Pack"
        );
        assert_eq!(
            readable("quaternius-junk-food-pack-apr-2017-ac5f2fc001a6f2"),
            "Quaternius Junk Food Pack Apr 2017"
        );
        assert_eq!(
            readable("fantasy-game-buttons-v9"),
            "Fantasy Game Buttons v9"
        );
        assert_eq!(readable("Anime_Character_Voice"), "Anime Character Voice");
        assert_eq!(readable("Car Kit"), "Car Kit");
        assert_eq!(
            readable("MOBA Character - Voice Pack"),
            "MOBA Character - Voice Pack"
        );
        assert_eq!(readable("30_Tools"), "30 Tools");
    }

    use super::*;
    fn e(p: &str) -> Entry {
        Entry {
            path: p.into(),
            size: 1,
            mtime: 0,
        }
    }
    #[test]
    fn finds_packs() {
        let mut es = vec![
            e("Kenney/Readme.html"),
            e("Kenney/2D assets/Pack A/License.txt"),
            e("Kenney/2D assets/Pack A/Preview.png"),
            e("Kenney/2D assets/Pack A/Tiles/tile_0001.png"),
            e("Kenney/2D assets/Pack B/License.txt"),
            e("Kenney/2D assets/Pack B/PNG/a.png"),
            e("Quaternius/Nature/Trees - 2020/FBX/Tree.fbx"),
            e("Quaternius/Nature/Trees - 2020/OBJ/Tree.obj"),
            e("Quaternius/Nature/Trees - 2020/Preview.png"),
            e("Quaternius/Nature/Rocks/Preview.png"),
            e("Quaternius/Nature/Rocks/FBX/Rock.fbx"),
            e("Music/a.zip"),
            e("Music/a.zip!/A/track.wav"),
            e("Music/a.zip!/A/track.ogg"),
            e("Music/b.zip"),
            e("Music/b.zip!/one.wav"),
        ];
        es.sort_by(|a, b| a.path.cmp(&b.path));
        let t = Tree::build(&es);
        let packs = discover(&t, &es);
        let roots: Vec<&str> = packs.iter().map(|p| p.root.as_str()).collect();
        assert_eq!(
            roots,
            vec![
                "Kenney/2D assets/Pack A",
                "Kenney/2D assets/Pack B",
                "Music/a.zip!",
                "Music/b.zip!",
                "Quaternius/Nature/Rocks",
                "Quaternius/Nature/Trees - 2020",
            ]
        );
        assert_eq!(packs[3].name, "b");
        // Collection readme is inherited evidence.
        assert_eq!(packs[0].inherited_docs.len(), 1);
    }

    #[test]
    fn zip_and_folder_share_id() {
        let mut es = vec![
            e("A/Pack/x.png"),
            e("A/Pack/License.txt"),
            e("A/other/y.png"),
            e("A/other/Preview.png"),
            e("B/Pack.zip"),
            e("B/Pack.zip!/Pack/x.png"),
            e("B/Pack.zip!/Pack/License.txt"),
            e("B/other/z.png"),
            e("B/other/Preview.png"),
        ];
        es.sort_by(|a, b| a.path.cmp(&b.path));
        let t = Tree::build(&es);
        let packs = discover(&t, &es);
        let a = packs.iter().find(|p| p.root == "A/Pack").unwrap();
        let b = packs
            .iter()
            .find(|p| p.root.starts_with("B/Pack.zip!"))
            .unwrap();
        assert_eq!(a.id, b.id);
    }

    fn discover_in(name: &str, paths: &[&str]) -> Vec<PackDraft> {
        let mut es: Vec<Entry> = paths.iter().map(|p| e(p)).collect();
        es.sort_by(|a, b| a.path.cmp(&b.path));
        let mut t = Tree::build(&es);
        t.root_name = name.into();
        discover(&t, &es)
    }

    /// A pack's own folder added as a library folder is one pack, not one per format folder.
    #[test]
    fn a_pack_added_on_its_own_is_one_pack() {
        let car_kit = discover_in(
            "Car Kit",
            &[
                "License.txt",
                "Preview.png",
                "Overview.html",
                "Models/GLB format/sedan.glb",
                "Models/FBX format/sedan.fbx",
                "Models/OBJ format/sedan.obj",
                "Previews/sedan.png",
            ],
        );
        assert_eq!(car_kit.len(), 1);
        assert_eq!(car_kit[0].root, "");
        assert_eq!(car_kit[0].name, "Car Kit");

        // Quaternius: no license file, a preview, one folder per format.
        let monsters = discover_in(
            "Cute Animated Monsters - Aug 2020",
            &[
                "Preview.jpg",
                "Blends/Dragon.blend",
                "FBX/Dragon.fbx",
                "glTF/Dragon.gltf",
                "OBJ/Dragon.obj",
                "Textures/Dragon_Texture.png",
            ],
        );
        assert_eq!(monsters.len(), 1);
        assert_eq!(monsters[0].name, "Cute Animated Monsters - Aug 2020");
    }

    /// A whole library with a stray format folder is still a collection of packs.
    #[test]
    fn a_library_with_a_stray_textures_folder_is_not_one_pack() {
        let packs = discover_in(
            "Game Assets",
            &[
                "Pack A/License.txt",
                "Pack A/a.png",
                "Pack B/License.txt",
                "Pack B/b.png",
                "Textures/stone.png",
            ],
        );
        let roots: Vec<&str> = packs.iter().map(|p| p.root.as_str()).collect();
        assert_eq!(roots, vec!["Pack A", "Pack B", "Textures"]);
    }

    /// Only a collection's license and readme are inherited, not every page next to them.
    #[test]
    fn only_license_and_readme_files_are_inherited() {
        let es: Vec<Entry> = {
            let mut v: Vec<Entry> = [
                "Library/README.md",
                "Library/music-shortlist.html",
                "Library/Pack A/a.png",
                "Library/Pack A/Preview.png",
                "Library/Pack B/b.png",
                "Library/Pack B/Preview.png",
            ]
            .iter()
            .map(|p| e(p))
            .collect();
            v.sort_by(|a, b| a.path.cmp(&b.path));
            v
        };
        let t = Tree::build(&es);
        let packs = discover(&t, &es);
        assert_eq!(packs.len(), 2);
        for p in &packs {
            let names: Vec<&str> = p.inherited_docs.iter().map(|&f| es[f].name()).collect();
            assert_eq!(names, vec!["README.md"], "{}", p.root);
        }
    }
}
