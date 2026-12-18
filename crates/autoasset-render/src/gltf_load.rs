//! glTF 2.0 (.glb and .gltf) loading with the `gltf` crate. External buffers and images go through the
//! resolver; data URIs are decoded here.

use std::borrow::Cow;
use std::collections::{HashMap, HashSet};

use anyhow::{Result, anyhow};
use base64::Engine;
use gltf::mesh::Mode;
use gltf::{Gltf, Node};

use crate::Resolver;
use crate::math::{IDENTITY, M4, linear_to_srgb, mul, normalize, point, vector};
use crate::scene::{Builder, Material};

const MAX_DEPTH: usize = 64;

pub fn load(bytes: &[u8], resolver: &dyn Resolver, b: &mut Builder) -> Result<()> {
    let gltf = match Gltf::from_slice(bytes) {
        Ok(g) => g,
        // Many exporters write files with small spec violations; read them anyway (panics are caught).
        Err(gltf::Error::Validation(_)) => Gltf::from_slice_without_validation(bytes)?,
        Err(e) => return Err(anyhow!("glTF: {e}")),
    };
    let doc = &gltf.document;

    let mut buffers: Vec<Option<Cow<[u8]>>> = Vec::new();
    for buf in doc.buffers() {
        let data: Option<Cow<[u8]>> = match buf.source() {
            gltf::buffer::Source::Bin => gltf.blob.as_deref().map(Cow::Borrowed),
            gltf::buffer::Source::Uri(uri) => match decode_data_uri(uri) {
                Some(data) => data.map(Cow::Owned),
                None => {
                    let path = percent_decode(uri);
                    b.add_external_file(&path);
                    read_ref(resolver, uri, &path).map(Cow::Owned)
                }
            },
        };
        buffers.push(data.filter(|d| d.len() >= buf.length()));
    }

    for img in doc.images() {
        if let gltf::image::Source::Uri { uri, .. } = img.source()
            && !uri.starts_with("data:")
        {
            b.add_texture_ref(&percent_decode(uri));
        }
    }

    let info = b.info();
    info.meshes = doc.meshes().len() as u32;
    info.materials = doc.materials().len() as u32;
    info.animations = doc.animations().len() as u32;
    info.bones = doc
        .skins()
        .flat_map(|s| s.joints().map(|j| j.index()))
        .collect::<HashSet<_>>()
        .len() as u32;

    // Collect mesh instances with their world transforms.
    let mut instances: Vec<(gltf::Mesh, M4)> = Vec::new();
    let roots: Vec<Node> = match doc.default_scene().or_else(|| doc.scenes().next()) {
        Some(scene) => scene.nodes().collect(),
        None => {
            let children: HashSet<usize> = doc
                .nodes()
                .flat_map(|n| n.children().map(|c| c.index()))
                .collect();
            doc.nodes()
                .filter(|n| !children.contains(&n.index()))
                .collect()
        }
    };
    for node in roots {
        collect(node, &IDENTITY, 0, &mut instances);
    }

    let mut triangles = 0u64;
    for (mesh, _) in &instances {
        for prim in mesh.primitives() {
            let Some(pos) = prim.get(&gltf::Semantic::Positions) else {
                continue;
            };
            let n = prim.indices().map_or(pos.count(), |a| a.count()) as u64;
            let tris = match prim.mode() {
                Mode::Triangles => n / 3,
                Mode::TriangleStrip | Mode::TriangleFan => n.saturating_sub(2),
                _ => 0,
            };
            if tris == 0 {
                continue;
            }
            triangles += tris;
            let info = b.info();
            info.vertices += pos.count() as u64;
            info.has_uvs |= prim.get(&gltf::Semantic::TexCoords(0)).is_some();
            info.has_vertex_colors |= prim.get(&gltf::Semantic::Colors(0)).is_some();
        }
    }
    b.info().triangles = triangles;
    b.check_triangle_cap(triangles)?;

    let mut materials: HashMap<Option<usize>, (u32, u32)> = HashMap::new();
    for (mesh, world) in &instances {
        for prim in mesh.primitives() {
            let mode = prim.mode();
            if !matches!(
                mode,
                Mode::Triangles | Mode::TriangleStrip | Mode::TriangleFan
            ) {
                continue;
            }
            let reader = prim.reader(|buf| buffers.get(buf.index()).and_then(|d| d.as_deref()));
            let Some(positions) = reader.read_positions() else {
                continue;
            };

            let (material, uv_set) = if b.geometry {
                let gm = prim.material();
                *materials
                    .entry(gm.index())
                    .or_insert_with(|| material(&gm, &buffers, resolver, b))
            } else {
                (0, 0)
            };
            let (normals, uvs, colors) = if b.geometry {
                (
                    reader.read_normals().map(|n| n.collect::<Vec<_>>()),
                    reader
                        .read_tex_coords(uv_set)
                        .map(|t| t.into_f32().collect::<Vec<_>>()),
                    reader
                        .read_colors(0)
                        .map(|c| c.into_rgba_f32().collect::<Vec<_>>()),
                )
            } else {
                (None, None, None)
            };

            b.begin_draw(material);
            let mut count = 0u32;
            for (i, p) in positions.enumerate() {
                let n = normals
                    .as_ref()
                    .and_then(|v| v.get(i))
                    .map(|n| normalize(vector(world, *n)));
                let uv = uvs.as_ref().and_then(|v| v.get(i)).copied();
                let c = colors.as_ref().and_then(|v| v.get(i)).map(|c| {
                    let s = |x: f32| (linear_to_srgb(x) * 255.0 + 0.5) as u8;
                    [
                        s(c[0]),
                        s(c[1]),
                        s(c[2]),
                        (c[3].clamp(0.0, 1.0) * 255.0 + 0.5) as u8,
                    ]
                });
                b.vertex(point(world, p), n, uv, c);
                count += 1;
            }
            if !b.geometry {
                continue;
            }
            let indices: Vec<u32> = match reader.read_indices() {
                Some(i) => i.into_u32().collect(),
                None => (0..count).collect(),
            };
            match mode {
                Mode::Triangles => {
                    for t in indices.as_chunks::<3>().0 {
                        b.triangle(t[0], t[1], t[2]);
                    }
                }
                Mode::TriangleStrip => {
                    for (i, t) in indices.windows(3).enumerate() {
                        if i % 2 == 0 {
                            b.triangle(t[0], t[1], t[2])
                        } else {
                            b.triangle(t[1], t[0], t[2])
                        }
                    }
                }
                _ => {
                    for t in indices.windows(2).skip(1) {
                        b.triangle(indices[0], t[0], t[1]);
                    }
                }
            }
        }
    }
    Ok(())
}

fn collect<'a>(node: Node<'a>, parent: &M4, depth: usize, out: &mut Vec<(gltf::Mesh<'a>, M4)>) {
    if depth > MAX_DEPTH {
        return;
    }
    let world = mul(parent, &node.transform().matrix());
    if let Some(mesh) = node.mesh() {
        // glTF ignores a skinned mesh node's own transform; with no skinning applied, the vertices
        // as stored are the bind pose in model space.
        out.push((
            mesh,
            if node.skin().is_some() {
                IDENTITY
            } else {
                world
            },
        ));
    }
    for child in node.children() {
        collect(child, &world, depth + 1, out);
    }
}

/// Builds a material, decoding its base colour texture. Returns (material, texcoord set).
fn material(
    gm: &gltf::Material,
    buffers: &[Option<Cow<[u8]>>],
    resolver: &dyn Resolver,
    b: &mut Builder,
) -> (u32, u32) {
    let (factor, tex) = match gm.pbr_specular_glossiness() {
        Some(sg) => (sg.diffuse_factor(), sg.diffuse_texture()),
        None => {
            let pbr = gm.pbr_metallic_roughness();
            (pbr.base_color_factor(), pbr.base_color_texture())
        }
    };
    let uv_set = tex.as_ref().map_or(0, |t| t.tex_coord());
    let texture = tex.and_then(|info| {
        let img = info.texture().source();
        match img.source() {
            gltf::image::Source::View { view, mime_type } => {
                let key = format!(
                    "#image{}.{}",
                    img.index(),
                    mime_type.rsplit('/').next().unwrap_or("png")
                );
                b.texture(&key, || {
                    let data = buffers.get(view.buffer().index())?.as_deref()?;
                    data.get(view.offset()..view.offset().checked_add(view.length())?)
                        .map(<[u8]>::to_vec)
                })
            }
            gltf::image::Source::Uri { uri, .. } => match decode_data_uri(uri) {
                Some(data) => b.texture(&format!("#image{}", img.index()), || data),
                None => {
                    let path = percent_decode(uri);
                    b.texture(&path, || read_ref(resolver, uri, &path))
                }
            },
        }
    });
    let alpha_cutoff = match gm.alpha_mode() {
        gltf::material::AlphaMode::Opaque => None,
        gltf::material::AlphaMode::Mask => Some(gm.alpha_cutoff().unwrap_or(0.5)),
        gltf::material::AlphaMode::Blend => Some(0.5),
    };
    let color = [
        linear_to_srgb(factor[0]),
        linear_to_srgb(factor[1]),
        linear_to_srgb(factor[2]),
        factor[3],
    ];
    (
        b.material(Material {
            color,
            texture,
            alpha_only: false,
            alpha_cutoff,
        }),
        uv_set,
    )
}

fn read_ref(resolver: &dyn Resolver, raw: &str, decoded: &str) -> Option<Vec<u8>> {
    resolver.read(decoded).or_else(|| {
        if raw != decoded {
            resolver.read(raw)
        } else {
            None
        }
    })
}

/// `Some(None)` for a data URI that fails to decode, `None` when `uri` is not a data URI.
fn decode_data_uri(uri: &str) -> Option<Option<Vec<u8>>> {
    let rest = uri.strip_prefix("data:")?;
    let Some((header, payload)) = rest.split_once(',') else {
        return Some(None);
    };
    if header.ends_with(";base64") {
        Some(
            base64::engine::general_purpose::STANDARD
                .decode(payload.trim())
                .ok(),
        )
    } else {
        Some(Some(percent_decode(payload).into_bytes()))
    }
}

pub fn percent_decode(s: &str) -> String {
    if !s.contains('%') {
        return s.to_string();
    }
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%'
            && i + 2 < bytes.len()
            && let Ok(v) = u8::from_str_radix(
                std::str::from_utf8(&bytes[i + 1..i + 3]).unwrap_or("zz"),
                16,
            )
        {
            out.push(v);
            i += 3;
        } else {
            out.push(bytes[i]);
            i += 1;
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}
