//! What a file is, from its name alone.

use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize, PartialOrd, Ord)]
#[serde(rename_all = "lowercase")]
pub enum Kind {
    Model,
    Image,
    Audio,
    Font,
    Video,
    Doc,
    Archive,
    Engine,
    Other,
}

impl Kind {
    pub fn as_str(self) -> &'static str {
        match self {
            Kind::Model => "model",
            Kind::Image => "image",
            Kind::Audio => "audio",
            Kind::Font => "font",
            Kind::Video => "video",
            Kind::Doc => "doc",
            Kind::Archive => "archive",
            Kind::Engine => "engine",
            Kind::Other => "other",
        }
    }
    pub fn parse(s: &str) -> Option<Kind> {
        Some(match s {
            "model" | "3d" => Kind::Model,
            "image" | "2d" => Kind::Image,
            "audio" | "sound" => Kind::Audio,
            "font" => Kind::Font,
            "video" => Kind::Video,
            "doc" => Kind::Doc,
            "archive" => Kind::Archive,
            "engine" => Kind::Engine,
            "other" => Kind::Other,
            _ => return None,
        })
    }
    /// Kinds that become browsable assets.
    pub fn is_asset(self) -> bool {
        matches!(
            self,
            Kind::Model | Kind::Image | Kind::Audio | Kind::Font | Kind::Video
        )
    }
}

/// What a file does inside its pack.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Role {
    /// Shown in the catalog as (part of) an asset.
    Asset,
    /// A license, terms or credits file.
    License,
    /// A readme, guide or other document.
    Doc,
    /// Where the pack came from (a .url shortcut, a store page link).
    Origin,
    /// A pack preview or sample image.
    Preview,
    /// A texture or other file used by a model; reachable through the model, not browsed alone.
    Dependency,
    /// Engine leftovers and OS junk: Unity .meta, Godot .import, Thumbs.db. Hidden.
    Hidden,
    /// An archive whose members are indexed separately.
    Archive,
    Other,
}

impl Role {
    pub fn as_str(self) -> &'static str {
        match self {
            Role::Asset => "asset",
            Role::License => "license",
            Role::Doc => "doc",
            Role::Origin => "origin",
            Role::Preview => "preview",
            Role::Dependency => "dependency",
            Role::Hidden => "hidden",
            Role::Archive => "archive",
            Role::Other => "other",
        }
    }
}

pub fn ext_of(name: &str) -> String {
    match name.rfind('.') {
        Some(i) if i > 0 && i + 1 < name.len() => name[i + 1..].to_ascii_lowercase(),
        _ => String::new(),
    }
}

pub fn stem_of(name: &str) -> &str {
    match name.rfind('.') {
        Some(i) if i > 0 => &name[..i],
        _ => name,
    }
}

pub fn kind_of_ext(ext: &str) -> Kind {
    match ext {
        "glb" | "gltf" | "fbx" | "obj" | "dae" | "blend" | "stl" | "ply" | "3ds" | "vox"
        | "usd" | "usda" | "usdc" | "usdz" | "x3d" | "max" | "ma" | "mb" | "c4d" | "3mf" | "x" => {
            Kind::Model
        }
        "png" | "jpg" | "jpeg" | "webp" | "gif" | "tga" | "bmp" | "tif" | "tiff" | "psd"
        | "exr" | "hdr" | "dds" | "ktx" | "ktx2" | "svg" | "aseprite" | "ase" | "kra" | "xcf"
        | "qoi" | "ico" | "pcx" | "avif" | "jxl" | "ai" | "eps" | "pyxel" => Kind::Image,
        "wav" | "ogg" | "mp3" | "flac" | "aiff" | "aif" | "m4a" | "opus" | "wma" | "mid"
        | "midi" | "xm" | "mod" | "it" | "s3m" => Kind::Audio,
        "ttf" | "otf" | "woff" | "woff2" | "ttc" => Kind::Font,
        "mp4" | "webm" | "mov" | "avi" | "mkv" | "m4v" => Kind::Video,
        "txt" | "md" | "html" | "htm" | "pdf" | "rtf" | "doc" | "docx" | "url" | "webloc"
        | "odt" | "nfo" => Kind::Doc,
        "zip" | "rar" | "7z" | "gz" | "tgz" | "tar" | "bz2" | "xz" | "unitypackage" => {
            Kind::Archive
        }
        // Engine project files: useful inside an engine, not browsable here.
        "meta" | "import" | "ctex" | "stex" | "ctexarray" | "scn" | "res" | "tscn" | "tres"
        | "gd" | "godot" | "uid" | "asset" | "mat" | "prefab" | "controller" | "anim"
        | "overridecontroller" | "unity" | "physicmaterial" | "physicsmaterial2d" | "shader"
        | "shadergraph" | "shadersubgraph" | "cginc" | "hlsl" | "cs" | "asmdef" | "asmref"
        | "mask" | "mixer" | "playable" | "spriteatlas" | "lighting" | "terrainlayer"
        | "renderTexture" | "rendertexture" | "flare" | "guiskin" | "fontsettings" | "brush"
        | "preset" | "uasset" | "umap" | "uproject" | "uplugin" | "ubulk" | "uexp" | "dll"
        | "pdb" | "so" | "dylib" | "exe" | "lib" | "a" => Kind::Engine,
        _ => Kind::Other,
    }
}

/// Files that are never shown: engine sidecars and OS junk.
pub fn is_junk_name(name: &str) -> bool {
    let lower = name.to_ascii_lowercase();
    matches!(
        lower.as_str(),
        "thumbs.db" | "desktop.ini" | ".ds_store" | "ehthumbs.db" | "icon\r" | ".gdignore"
    ) || lower.starts_with("._")
}

/// Directories skipped entirely while walking.
pub fn is_skipped_dir(name: &str) -> bool {
    name.starts_with('.')
        || matches!(
            name,
            "__MACOSX" | "node_modules" | "$RECYCLE.BIN" | "System Volume Information"
        )
}

fn words(name: &str) -> String {
    stem_of(name)
        .to_ascii_lowercase()
        .replace(['_', '-', '.'], " ")
}

pub fn is_license_name(name: &str) -> bool {
    let w = words(name);
    let ext = ext_of(name);
    if !matches!(
        ext.as_str(),
        "txt" | "md" | "html" | "htm" | "pdf" | "rtf" | "" | "docx" | "odt"
    ) {
        return false;
    }
    [
        "license",
        "licence",
        "licens",
        "copying",
        "terms",
        "eula",
        "copyright",
        "credits",
        "attribution",
        "legal",
    ]
    .iter()
    .any(|k| w.contains(k))
}

pub fn is_readme_name(name: &str) -> bool {
    let w = words(name);
    let ext = ext_of(name);
    if !matches!(
        ext.as_str(),
        "txt" | "md" | "html" | "htm" | "pdf" | "rtf" | "" | "nfo"
    ) {
        return false;
    }
    [
        "readme",
        "read me",
        "info",
        "instruction",
        "guide",
        "about",
        "description",
        "manual",
        "changelog",
        "notes",
        "documentation",
        "overview",
    ]
    .iter()
    .any(|k| w.contains(k))
}

pub fn is_origin_name(name: &str) -> bool {
    matches!(ext_of(name).as_str(), "url" | "webloc")
}

/// Score how much a file looks like a pack preview image. 0 means not a preview.
pub fn preview_score(name: &str) -> i32 {
    let w = words(name);
    let mut s = 0;
    for (k, n) in [
        ("preview", 100),
        ("overview", 95),
        ("cover", 90),
        ("showcase", 85),
        ("thumbnail", 70),
        ("sample", 65),
        ("screenshot", 60),
        ("banner", 45),
        ("promo", 45),
        ("example", 40),
    ] {
        if w.contains(k) {
            s = s.max(n);
        }
    }
    s
}

/// Folder names that organise files inside one pack by format, size or role. A folder that holds
/// one of these is a pack, not a collection of packs; and they are ignored when grouping variants.
pub fn is_role_dir(name: &str) -> bool {
    let l = name.to_ascii_lowercase();
    let l = l.trim();
    matches!(
        l,
        "fbx"
            | "obj"
            | "gltf"
            | "glb"
            | "dae"
            | "stl"
            | "blend"
            | "blends"
            | "blender"
            | "blend files"
            | "fbx files"
            | "obj files"
            | "gltf files"
            | "glb files"
            | "fbx (unity)"
            | "fbx(unity)"
            | "png"
            | "pngs"
            | "jpg"
            | "jpeg"
            | "svg"
            | "psd"
            | "tga"
            | "webp"
            | "gif"
            | "wav"
            | "ogg"
            | "mp3"
            | "flac"
            | "ttf"
            | "otf"
            | "vector"
            | "vectors"
            | "source"
            | "sources"
            | "src"
            | "source files"
            | "raw"
            | "export"
            | "exports"
            | "exported"
            | "assets"
            | "art"
            | "content"
            | "files"
            | "data"
            | "models"
            | "meshes"
            | "mesh"
            | "textures"
            | "texture"
            | "materials"
            | "material"
            | "maps"
            | "sprites"
            | "spritesheet"
            | "spritesheets"
            | "sprite sheets"
            | "sprite sheet"
            | "sheets"
            | "tilesheet"
            | "tilesheets"
            | "tilemap"
            | "tilemaps"
            | "tileset"
            | "tilesets"
            | "tiles"
            | "frames"
            | "animations"
            | "anims"
            | "animation"
            | "previews"
            | "preview"
            | "renders"
            | "render"
            | "screenshots"
            | "samples"
            | "unity"
            | "godot"
            | "unreal"
            | "gamemaker"
            | "rpg maker"
            | "rpgmaker"
            | "default size"
            | "double size"
            | "default"
            | "double"
            | "1x"
            | "2x"
            | "3x"
            | "4x"
            | "@1x"
            | "@2x"
            | "hd"
            | "sd"
            | "retina"
            | "high res"
            | "low res"
            | "hi-res"
            | "lo-res"
            | "individual sprites"
            | "individual"
            | "separated"
            | "separate"
            | "singles"
            | "aseprite"
            | "ase"
            | "prefabs"
            | "scenes"
            | "audio files"
            | "sound files"
    ) || is_size_dir(l)
        || is_format_dir(l)
}

/// `FBX format`, `GLB formats`, `OBJ version`: one format of the same models (Kenney's layout).
fn is_format_dir(l: &str) -> bool {
    let Some((fmt, word)) = l.rsplit_once(' ') else {
        return false;
    };
    matches!(word, "format" | "formats" | "version" | "versions")
        && matches!(
            fmt.trim(),
            "fbx" | "obj" | "gltf" | "glb" | "dae" | "stl" | "blend" | "usd" | "usdz" | "3ds"
        )
}

/// `16x16`, `32 X 32`, `64×64`, `128px`, `256x256px`: the same art at another size.
fn is_size_dir(l: &str) -> bool {
    let num = |s: &str| {
        let s = s.trim();
        !s.is_empty() && s.len() <= 5 && s.bytes().all(|b| b.is_ascii_digit())
    };
    let (core, px) = match l.strip_suffix("px") {
        Some(c) => (c.trim(), true),
        None => (l, false),
    };
    match core.split_once(['x', '×']) {
        Some((w, h)) => num(w) && num(h),
        None => px && num(core),
    }
}

/// Folder names under which images are model textures rather than standalone art.
pub fn is_texture_dir(name: &str) -> bool {
    let l = name.to_ascii_lowercase();
    matches!(
        l.trim(),
        "textures" | "texture" | "materials" | "material" | "maps" | "tex" | "texturas"
    )
}

/// A sort rank among formats of the same asset: lower is preferred as the primary file.
pub fn format_rank(ext: &str) -> u8 {
    match ext {
        "glb" => 0,
        "gltf" => 1,
        "fbx" => 2,
        "obj" => 3,
        "dae" => 4,
        "vox" => 5,
        "stl" => 6,
        "ply" => 7,
        "blend" => 8,
        "png" => 0,
        "webp" => 1,
        "jpg" | "jpeg" => 2,
        "gif" => 3,
        "tga" => 4,
        "bmp" => 5,
        "qoi" => 6,
        "tif" | "tiff" => 7,
        "exr" | "hdr" => 8,
        "dds" | "ktx" | "ktx2" => 9,
        "svg" => 10,
        "psd" | "aseprite" | "ase" | "kra" | "xcf" | "ai" | "eps" => 12,
        "wav" => 0,
        "flac" => 1,
        "ogg" => 2,
        "opus" => 3,
        "mp3" => 4,
        "m4a" => 5,
        "aiff" | "aif" => 6,
        "ttf" => 0,
        "otf" => 1,
        "woff2" => 2,
        "woff" => 3,
        _ => 20,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn names() {
        assert_eq!(ext_of("Tree.FBX"), "fbx");
        assert_eq!(ext_of(".hidden"), "");
        assert!(is_license_name("License.txt"));
        assert!(is_license_name("LICENSE"));
        assert!(!is_license_name("license_plate.png"));
        assert!(is_readme_name("Readme.html"));
        assert_eq!(kind_of_ext("meta"), Kind::Engine);
        assert!(preview_score("Preview.png") > 0);
        assert!(is_role_dir("FBX"));
    }
}

#[cfg(test)]
mod size_dir_tests {
    use super::is_role_dir;
    #[test]
    fn size_dirs() {
        for d in [
            "16x16",
            "24X24",
            "32 x 32",
            "64×64",
            "128px",
            "256x256px",
            "FBX format",
            "GLB Format",
            "OBJ formats",
        ] {
            assert!(is_role_dir(d), "{d}");
        }
        for d in [
            "128",
            "x",
            "box",
            "2024",
            "16x",
            "Pixel",
            "Car format",
            "format",
        ] {
            assert!(!is_role_dir(d), "{d}");
        }
    }
}
