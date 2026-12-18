//! The format-neutral scene every loader fills: world-space triangles plus materials and textures.

use std::collections::{HashMap, VecDeque};
use std::hash::{DefaultHasher, Hash, Hasher};
use std::io::Cursor;
use std::sync::{Arc, Mutex};

use anyhow::{Result, bail};

use crate::math::{V3, finite};
use crate::{MAX_RENDER_TRIANGLES, MAX_TEXTURE_SIZE, ModelInfo};

/// A decoded texture, downscaled to at most [`MAX_TEXTURE_SIZE`] per side.
pub struct Texture {
    pub width: u32,
    pub height: u32,
    pub pixels: Vec<[u8; 4]>,
    /// More than a few percent of texels are (nearly) fully transparent: a cutout texture such as
    /// leaves. Used for formats with no explicit alpha mode (FBX, OBJ).
    pub cutout: bool,
}

/// Material colours are sRGB-encoded, 0..1.
#[derive(Clone, Copy)]
pub struct Material {
    pub color: [f32; 4],
    pub texture: Option<u32>,
    /// The texture only supplies alpha (an opacity map with no colour map).
    pub alpha_only: bool,
    /// Discard pixels whose alpha is below this.
    pub alpha_cutoff: Option<f32>,
}

impl Default for Material {
    fn default() -> Self {
        Self {
            color: [0.8, 0.8, 0.8, 1.0],
            texture: None,
            alpha_only: false,
            alpha_cutoff: None,
        }
    }
}

/// A run of triangles (`first`..`first + count` in `Scene::indices`) sharing one material.
pub struct Draw {
    pub first: u32,
    pub count: u32,
    pub material: u32,
}

/// Everything the rasterizer needs, in world space with Y up. UVs use glTF's top-left origin.
#[derive(Default)]
pub struct Scene {
    pub info: ModelInfo,
    pub positions: Vec<V3>,
    /// Zero where the source had no normal: the rasterizer then uses the face normal.
    pub normals: Vec<V3>,
    pub uvs: Vec<[f32; 2]>,
    /// sRGB-encoded vertex colours (white when absent).
    pub colors: Vec<[u8; 4]>,
    pub indices: Vec<u32>,
    pub draws: Vec<Draw>,
    pub materials: Vec<Material>,
    pub textures: Vec<Arc<Texture>>,
}

/// Decoded textures shared between renders, keyed by a fingerprint of the encoded bytes, so models
/// in one pack that share a texture decode it once. Safe to share between threads.
pub struct TextureCache {
    max_entries: usize,
    inner: Mutex<CacheEntries>,
}

/// Decoded textures by fingerprint (`None` for files that failed to decode), and insertion order.
type CacheEntries = (HashMap<u64, Option<Arc<Texture>>>, VecDeque<u64>);

impl TextureCache {
    /// A cache holding at most `max_entries` textures (each at most 1 MiB decoded); the oldest
    /// entries are dropped first.
    pub fn new(max_entries: usize) -> Self {
        Self {
            max_entries: max_entries.max(1),
            inner: Mutex::new((HashMap::new(), VecDeque::new())),
        }
    }

    fn get_or_decode(&self, bytes: &[u8], name_hint: &str) -> Option<Arc<Texture>> {
        let key = fingerprint(bytes);
        if let Ok(inner) = self.inner.lock()
            && let Some(hit) = inner.0.get(&key)
        {
            return hit.clone();
        }
        // Decode outside the lock; two threads may race on the same texture, which is harmless.
        let tex = decode_texture(bytes, name_hint).map(Arc::new);
        if let Ok(mut inner) = self.inner.lock() {
            let (map, order) = &mut *inner;
            if map.insert(key, tex.clone()).is_none() {
                order.push_back(key);
            }
            while order.len() > self.max_entries {
                if let Some(old) = order.pop_front() {
                    map.remove(&old);
                }
            }
        }
        tex
    }
}

/// Hashes the length and up to three 16 KiB windows of the encoded file: cheap even for large images.
fn fingerprint(bytes: &[u8]) -> u64 {
    const W: usize = 16 * 1024;
    let mut h = DefaultHasher::new();
    bytes.len().hash(&mut h);
    if bytes.len() <= 3 * W {
        bytes.hash(&mut h);
    } else {
        let mid = bytes.len() / 2 - W / 2;
        bytes[..W].hash(&mut h);
        bytes[mid..mid + W].hash(&mut h);
        bytes[bytes.len() - W..].hash(&mut h);
    }
    h.finish()
}

pub struct Builder<'c> {
    /// False for `inspect`: only bounds and counts are kept, textures are never read.
    pub geometry: bool,
    pub scene: Scene,
    bbox: Option<(V3, V3)>,
    textures_by_key: HashMap<String, Option<u32>>,
    draw_base: u32,
    cache: Option<&'c TextureCache>,
}

impl<'c> Builder<'c> {
    pub fn new(geometry: bool, cache: Option<&'c TextureCache>) -> Self {
        Self {
            geometry,
            scene: Scene::default(),
            bbox: None,
            textures_by_key: HashMap::new(),
            draw_base: 0,
            cache,
        }
    }

    pub fn info(&mut self) -> &mut ModelInfo {
        &mut self.scene.info
    }

    pub fn add_texture_ref(&mut self, reference: &str) {
        push_unique(&mut self.scene.info.textures, reference);
    }

    pub fn add_external_file(&mut self, reference: &str) {
        push_unique(&mut self.scene.info.external_files, reference);
    }

    /// Refuses to build render geometry for very large models.
    pub fn check_triangle_cap(&self, triangles: u64) -> Result<()> {
        if self.geometry && triangles > MAX_RENDER_TRIANGLES {
            bail!("model has {triangles} triangles, over the {MAX_RENDER_TRIANGLES} render cap");
        }
        Ok(())
    }

    /// Decodes a texture once per `key`. Returns `None` in inspect mode or when it can't be read.
    pub fn texture(&mut self, key: &str, read: impl FnOnce() -> Option<Vec<u8>>) -> Option<u32> {
        if !self.geometry {
            return None;
        }
        if let Some(&slot) = self.textures_by_key.get(key) {
            return slot;
        }
        let cache = self.cache;
        let decoded = read().and_then(|bytes| match cache {
            Some(cache) => cache.get_or_decode(&bytes, key),
            None => decode_texture(&bytes, key).map(Arc::new),
        });
        let slot = decoded.map(|tex| {
            self.scene.textures.push(tex);
            self.scene.textures.len() as u32 - 1
        });
        self.textures_by_key.insert(key.to_string(), slot);
        slot
    }

    /// Many packs ship a texture named after a material but never link it (an OBJ without
    /// `map_Kd`, an FBX without texture nodes). Finds `<material name>.png` (or .jpg, .jpeg, .tga)
    /// through the resolver, records it as a reference and decodes it when drawing.
    pub fn texture_named(&mut self, material: &str, resolver: &dyn crate::Resolver) -> Option<u32> {
        let name = material.trim();
        if name.is_empty() || name.contains(['/', '\\']) {
            return None;
        }
        for ext in ["png", "jpg", "jpeg", "tga"] {
            let key = format!("{name}.{ext}");
            if !self.textures_by_key.contains_key(&key) && !resolver.exists(&key) {
                continue;
            }
            if !self.textures_by_key.contains_key(&key) {
                self.add_texture_ref(&key);
            }
            return self.texture(&key, || resolver.read(&key));
        }
        None
    }

    /// Whether a decoded texture looks like a cutout (see [`Texture::cutout`]).
    pub fn is_cutout(&self, texture: Option<u32>) -> bool {
        texture
            .and_then(|t| self.scene.textures.get(t as usize))
            .is_some_and(|t| t.cutout)
    }

    pub fn material(&mut self, material: Material) -> u32 {
        self.scene.materials.push(material);
        self.scene.materials.len() as u32 - 1
    }

    /// Starts a run of triangles. Vertices pushed after this are indexed from 0 by [`Builder::triangle`].
    pub fn begin_draw(&mut self, material: u32) {
        self.draw_base = self.scene.positions.len() as u32;
        if self.geometry {
            let first = self.scene.indices.len() as u32;
            self.scene.draws.push(Draw {
                first,
                count: 0,
                material,
            });
        }
    }

    /// Adds a world-space vertex. Always grows the bounds; stores data only when building geometry.
    pub fn vertex(
        &mut self,
        p: V3,
        normal: Option<V3>,
        uv: Option<[f32; 2]>,
        color: Option<[u8; 4]>,
    ) {
        let p = if finite(p) { p } else { [0.0; 3] };
        match &mut self.bbox {
            None => self.bbox = Some((p, p)),
            Some((lo, hi)) => {
                for i in 0..3 {
                    lo[i] = lo[i].min(p[i]);
                    hi[i] = hi[i].max(p[i]);
                }
            }
        }
        if self.geometry {
            let s = &mut self.scene;
            s.positions.push(p);
            s.normals
                .push(normal.filter(|n| finite(*n)).unwrap_or([0.0; 3]));
            s.uvs.push(
                uv.filter(|t| t[0].is_finite() && t[1].is_finite())
                    .unwrap_or([0.0; 2]),
            );
            s.colors.push(color.unwrap_or([255; 4]));
        }
    }

    /// Adds a triangle by indices relative to the current draw's first vertex. Out-of-range is skipped.
    pub fn triangle(&mut self, a: u32, b: u32, c: u32) {
        if !self.geometry {
            return;
        }
        let n = self.scene.positions.len() as u32 - self.draw_base;
        if a >= n || b >= n || c >= n {
            return;
        }
        let base = self.draw_base;
        self.scene
            .indices
            .extend_from_slice(&[base + a, base + b, base + c]);
        if let Some(draw) = self.scene.draws.last_mut() {
            draw.count += 3;
        }
    }

    pub fn finish(mut self) -> Scene {
        if let Some((lo, hi)) = self.bbox {
            self.scene.info.bbox_min = lo;
            self.scene.info.bbox_max = hi;
        }
        self.scene.draws.retain(|d| d.count > 0);
        self.scene
    }
}

fn push_unique(list: &mut Vec<String>, value: &str) {
    if !value.is_empty() && !list.iter().any(|v| v == value) {
        list.push(value.to_string());
    }
}

fn decode_texture(bytes: &[u8], name_hint: &str) -> Option<Texture> {
    let mut reader = image::ImageReader::new(Cursor::new(bytes))
        .with_guessed_format()
        .ok()?;
    if reader.format().is_none() {
        // TGA has no magic number, so fall back to the file extension.
        reader.set_format(image::ImageFormat::from_path(name_hint).ok()?);
    }
    let mut limits = image::Limits::default();
    limits.max_image_width = Some(16384);
    limits.max_image_height = Some(16384);
    limits.max_alloc = Some(512 * 1024 * 1024);
    reader.limits(limits);
    let mut img = reader.decode().ok()?;
    if img.width() > MAX_TEXTURE_SIZE || img.height() > MAX_TEXTURE_SIZE {
        let scale = MAX_TEXTURE_SIZE as f32 / img.width().max(img.height()) as f32;
        let w = ((img.width() as f32 * scale) as u32).max(1);
        let h = ((img.height() as f32 * scale) as u32).max(1);
        img = img.thumbnail_exact(w, h);
    }
    let rgba = img.into_rgba8();
    let (width, height) = rgba.dimensions();
    let pixels: Vec<[u8; 4]> = rgba.pixels().map(|p| p.0).collect();
    let clear = pixels.iter().filter(|p| p[3] < 16).count();
    let cutout = clear * 50 > pixels.len();
    Some(Texture {
        width,
        height,
        pixels,
        cutout,
    })
}
