//! Model inspection and headless CPU rendering. See docs/render.md.
//!
//! [`inspect`] reads a model's metadata without decoding textures or rasterising. [`render`] does the
//! same and draws a transparent-background thumbnail with a small software rasterizer: one thread, no
//! GPU, no window.

mod fbx;
mod gltf_load;
mod math;
mod obj;
mod raster;
mod scene;

pub use raster::{FOV_DEG, PITCH_DEG, YAW_DEG};
pub use scene::{Draw, Material, Scene, Texture, TextureCache};

use std::panic::{AssertUnwindSafe, catch_unwind};

use anyhow::{Result, anyhow};
use serde::{Deserialize, Serialize};

/// Models with more triangles than this are inspected but not rendered.
pub const MAX_RENDER_TRIANGLES: u64 = 2_000_000;
/// Textures are downscaled so neither side exceeds this before sampling.
pub const MAX_TEXTURE_SIZE: u32 = 512;
/// Largest thumbnail edge accepted by [`render`].
pub const MAX_RENDER_SIZE: u32 = 2048;

/// A 3D model file format.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ModelFormat {
    Glb,
    Gltf,
    Obj,
    Fbx,
}

impl ModelFormat {
    /// Format from a file extension, without the dot, case-insensitive.
    pub fn from_ext(ext: &str) -> Option<Self> {
        let ext = ext.strip_prefix('.').unwrap_or(ext);
        match ext.to_ascii_lowercase().as_str() {
            "glb" => Some(Self::Glb),
            "gltf" => Some(Self::Gltf),
            "obj" => Some(Self::Obj),
            "fbx" => Some(Self::Fbx),
            _ => None,
        }
    }
}

/// Reads files a model refers to (glTF .bin/images, OBJ .mtl and textures, FBX external textures).
///
/// `rel` is the reference exactly as written in the model (relative path, sometimes absolute or with
/// backslashes). Returns `None` when the file is missing. This crate never touches the filesystem for
/// dependencies itself.
pub trait Resolver {
    fn read(&self, rel: &str) -> Option<Vec<u8>>;
    /// Whether `rel` can be found, without reading it. Override when that is cheaper.
    fn exists(&self, rel: &str) -> bool {
        self.read(rel).is_some()
    }
}

/// A [`Resolver`] that finds nothing.
pub struct NoResolver;

impl Resolver for NoResolver {
    fn read(&self, _rel: &str) -> Option<Vec<u8>> {
        None
    }
}

impl<F: Fn(&str) -> Option<Vec<u8>>> Resolver for F {
    fn read(&self, rel: &str) -> Option<Vec<u8>> {
        self(rel)
    }
}

/// Metadata about one model file.
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ModelInfo {
    /// Triangles drawn, counting every instance in the scene graph.
    pub triangles: u64,
    /// Vertices drawn, counting every instance in the scene graph.
    pub vertices: u64,
    /// Mesh objects in the file (glTF meshes, FBX meshes, OBJ objects/groups).
    pub meshes: u32,
    /// Materials defined in the file (for OBJ: in the resolved .mtl files).
    pub materials: u32,
    pub animations: u32,
    pub bones: u32,
    /// Texture references as written in the file (deduped), for dependency copying. glTF URIs are
    /// percent-decoded; embedded textures are not listed.
    pub textures: Vec<String>,
    /// Every other external reference (glTF .bin, OBJ .mtl), as written.
    pub external_files: Vec<String>,
    /// Bounds in the model's up-axis-normalised (Y up) space. Zero when the model has no geometry.
    pub bbox_min: [f32; 3],
    pub bbox_max: [f32; 3],
    pub has_uvs: bool,
    pub has_vertex_colors: bool,
}

/// Reads a model's metadata. Reads external buffers and .mtl files through `resolver`, never textures.
pub fn inspect(format: ModelFormat, bytes: &[u8], resolver: &dyn Resolver) -> Result<ModelInfo> {
    guarded(|| Ok(load(format, bytes, resolver, false, None)?.info))
}

/// Inspects a model and renders a `size`×`size` thumbnail with a transparent background.
pub fn render(
    format: ModelFormat,
    bytes: &[u8],
    resolver: &dyn Resolver,
    size: u32,
) -> Result<(ModelInfo, image::RgbaImage)> {
    render_cached(format, bytes, resolver, size, None)
}

/// [`render`] with an optional [`TextureCache`] shared between calls (and threads), so models that use
/// the same texture files decode them once.
pub fn render_cached(
    format: ModelFormat,
    bytes: &[u8],
    resolver: &dyn Resolver,
    size: u32,
    cache: Option<&TextureCache>,
) -> Result<(ModelInfo, image::RgbaImage)> {
    if size == 0 || size > MAX_RENDER_SIZE {
        return Err(anyhow!(
            "render size {size} is outside 1..={MAX_RENDER_SIZE}"
        ));
    }
    guarded(|| {
        let scene = load(format, bytes, resolver, true, cache)?;
        let image = raster::render(&scene, size)?;
        Ok((scene.info, image))
    })
}

/// Loads a model into a [`Scene`] (world-space triangles, materials, decoded textures) for a
/// renderer of your own, such as a GPU preview.
pub fn load_scene(
    format: ModelFormat,
    bytes: &[u8],
    resolver: &dyn Resolver,
    cache: Option<&TextureCache>,
) -> Result<Scene> {
    guarded(|| load(format, bytes, resolver, true, cache))
}

fn load(
    format: ModelFormat,
    bytes: &[u8],
    resolver: &dyn Resolver,
    geometry: bool,
    cache: Option<&TextureCache>,
) -> Result<scene::Scene> {
    let mut builder = scene::Builder::new(geometry, cache);
    match format {
        ModelFormat::Glb | ModelFormat::Gltf => gltf_load::load(bytes, resolver, &mut builder)?,
        ModelFormat::Obj => obj::load(bytes, resolver, &mut builder)?,
        ModelFormat::Fbx => fbx::load(bytes, resolver, &mut builder)?,
    }
    Ok(builder.finish())
}

/// Runs `f`, turning a panic in any loader into an error.
fn guarded<T>(f: impl FnOnce() -> Result<T>) -> Result<T> {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(result) => result,
        Err(panic) => {
            let msg = panic
                .downcast_ref::<&str>()
                .map(|s| s.to_string())
                .or_else(|| panic.downcast_ref::<String>().cloned())
                .unwrap_or_else(|| "unknown panic".into());
            Err(anyhow!("loader panicked: {msg}"))
        }
    }
}

#[cfg(test)]
mod tests;
