//! FBX loading with `ufbx`. ufbx converts the scene to right-handed Y up; external textures come
//! through the resolver (ufbx itself never opens files here).

use anyhow::{Result, anyhow};

use crate::Resolver;
use crate::math::{M4, linear_to_srgb, normalize, point, vector};
use crate::scene::{Builder, Material};

const MEMORY_LIMIT: usize = 2 << 30;

pub fn load(bytes: &[u8], resolver: &dyn Resolver, b: &mut Builder) -> Result<()> {
    let limits = || ufbx::AllocatorOpts {
        memory_limit: MEMORY_LIMIT,
        ..Default::default()
    };
    let opts = ufbx::LoadOpts {
        temp_allocator: limits(),
        result_allocator: limits(),
        target_axes: ufbx::CoordinateAxes::right_handed_y_up(),
        space_conversion: ufbx::SpaceConversion::AdjustTransforms,
        generate_missing_normals: true,
        ignore_embedded: !b.geometry,
        ignore_animation: true,
        load_external_files: false,
        file_format: ufbx::FileFormat::Fbx,
        ..Default::default()
    };
    let scene = ufbx::load_memory(bytes, opts)
        .map_err(|e| anyhow!("FBX: {} {}", e.description.as_ref() as &str, e.info()))?;

    for tex in &scene.textures {
        if tex.type_ == ufbx::TextureType::File {
            b.add_texture_ref(texture_ref(tex));
        }
    }
    for m in &scene.materials {
        if base_texture(m).is_none() {
            b.texture_named(&m.element.name, resolver);
        }
    }
    let info = b.info();
    info.meshes = scene.meshes.len() as u32;
    info.materials = scene.materials.len() as u32;
    info.animations = scene.anim_stacks.len() as u32;
    info.bones = scene.bones.len() as u32;

    // Some files hide helper or LOD meshes; draw only visible ones unless none are visible.
    let mut nodes: Vec<&ufbx::Node> = scene
        .nodes
        .iter()
        .filter(|n| n.mesh.is_some())
        .map(|n| n.as_ref())
        .collect();
    if nodes.iter().any(|n| n.visible) {
        nodes.retain(|n| n.visible);
    }

    let mut triangles = 0u64;
    for node in &nodes {
        let Some(mesh) = node.mesh.as_ref() else {
            continue;
        };
        triangles += mesh.num_triangles as u64;
        let info = b.info();
        info.vertices += mesh.num_vertices as u64;
        info.has_uvs |= mesh.vertex_uv.exists;
        info.has_vertex_colors |= mesh.vertex_color.exists;
    }
    b.info().triangles = triangles;
    b.check_triangle_cap(triangles)?;

    // Blender's FBX exporter writes linear material colours; other tools mostly write display values.
    let linear = matches!(
        scene.metadata.exporter,
        ufbx::Exporter::BlenderBinary | ufbx::Exporter::BlenderAscii
    ) || scene.metadata.creator.contains("Blender");
    let mut built: Vec<Option<u32>> = vec![None; scene.materials.len()];
    let mut default_material = None;
    let mut tri = vec![0u32; 3 * scene.metadata.max_face_triangles.max(1)];
    for node in &nodes {
        let Some(mesh) = node.mesh.as_ref() else {
            continue;
        };
        let world = to_m4(&node.geometry_to_world);
        let normal_m = to_m4(&ufbx::matrix_for_normals(&node.geometry_to_world));
        let use_colors = mesh.vertex_color.exists
            && mesh
                .vertex_color
                .values
                .iter()
                .any(|c| c.x.max(c.y).max(c.z) > 0.05);
        let materials = if node.materials.is_empty() {
            &mesh.materials
        } else {
            &node.materials
        };

        for part in mesh.material_parts.iter() {
            if part.num_triangles == 0 {
                continue;
            }
            let material = if !b.geometry {
                0
            } else if let Some(m) = materials.get(part.index as usize) {
                let id = m.element.typed_id as usize;
                match built.get(id).copied().flatten() {
                    Some(x) => x,
                    None => {
                        let x = material(m, linear, resolver, b);
                        if let Some(slot) = built.get_mut(id) {
                            *slot = Some(x);
                        }
                        x
                    }
                }
            } else {
                *default_material.get_or_insert_with(|| b.material(Material::default()))
            };
            b.begin_draw(material);
            if !b.geometry {
                // Inspect: bounds only, from the part's corners.
                for &fi in part.face_indices.iter() {
                    let Some(face) = mesh.faces.get(fi as usize) else {
                        continue;
                    };
                    for ix in face.index_begin..face.index_begin + face.num_indices {
                        if let Some(&vi) = mesh.vertex_position.indices.get(ix as usize)
                            && let Some(p) = mesh.vertex_position.values.get(vi as usize)
                        {
                            b.vertex(
                                point(&world, [p.x as f32, p.y as f32, p.z as f32]),
                                None,
                                None,
                                None,
                            );
                        }
                    }
                }
                continue;
            }
            let mut corner = 0u32;
            for &fi in part.face_indices.iter() {
                let Some(&face) = mesh.faces.get(fi as usize) else {
                    continue;
                };
                if face.num_indices < 3 {
                    continue;
                }
                let n = ufbx::triangulate_face(&mut tri, mesh, face) as usize;
                for &ix in &tri[..n * 3] {
                    let ix = ix as usize;
                    let p = mesh.vertex_position[ix];
                    let nrm = mesh.vertex_normal.exists.then(|| {
                        let n = mesh.vertex_normal[ix];
                        normalize(vector(&normal_m, [n.x as f32, n.y as f32, n.z as f32]))
                    });
                    let uv = mesh.vertex_uv.exists.then(|| {
                        let t = mesh.vertex_uv[ix];
                        [t.x as f32, 1.0 - t.y as f32]
                    });
                    let col = use_colors.then(|| {
                        let c = mesh.vertex_color[ix];
                        let u = |x: f64| (x.clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
                        [u(c.x), u(c.y), u(c.z), u(c.w)]
                    });
                    b.vertex(
                        point(&world, [p.x as f32, p.y as f32, p.z as f32]),
                        nrm,
                        uv,
                        col,
                    );
                }
                for t in 0..n as u32 {
                    b.triangle(corner + t * 3, corner + t * 3 + 1, corner + t * 3 + 2);
                }
                corner += n as u32 * 3;
            }
        }
    }
    Ok(())
}

fn base_texture(m: &ufbx::Material) -> Option<&ufbx::Texture> {
    m.pbr
        .base_color
        .texture
        .as_ref()
        .or(m.fbx.diffuse_color.texture.as_ref())
        .map(|t| &**t)
}

fn material(m: &ufbx::Material, linear: bool, resolver: &dyn Resolver, b: &mut Builder) -> u32 {
    let base = base_texture(m);
    let opacity = [
        &m.pbr.opacity,
        &m.fbx.transparency_color,
        &m.fbx.transparency_factor,
    ]
    .into_iter()
    .find_map(|map| map.texture.as_ref());
    let texture = match base {
        Some(t) => load_texture(t, resolver, b),
        None if opacity.is_none() => b.texture_named(&m.element.name, resolver),
        None => None,
    };
    let color = if texture.is_some() {
        // Exporters often leave a grey or black diffuse colour next to a texture; engines show the
        // texture as is.
        [1.0, 1.0, 1.0, 1.0]
    } else {
        let c = m.pbr.base_color.value_vec4;
        let f = &m.pbr.base_factor;
        let f = if f.has_value && f.value_vec4.x > 0.05 {
            f.value_vec4.x
        } else {
            1.0
        };
        let rgb = [(c.x * f) as f32, (c.y * f) as f32, (c.z * f) as f32];
        let rgb = if linear { rgb.map(linear_to_srgb) } else { rgb };
        [rgb[0], rgb[1], rgb[2], 1.0]
    };
    // An opacity map without a colour map: sample it for alpha only.
    let (texture, alpha_only) = match (texture, opacity) {
        (None, Some(t)) => (load_texture(t, resolver, b), true),
        _ => (texture, false),
    };
    let cutout = opacity.is_some() || b.is_cutout(texture);
    b.material(Material {
        color,
        texture,
        alpha_only,
        alpha_cutoff: cutout.then_some(0.5),
    })
}

/// Decodes a file texture: embedded content first, then the file names through the resolver.
fn load_texture(t: &ufbx::Texture, resolver: &dyn Resolver, b: &mut Builder) -> Option<u32> {
    let file = if t.type_ == ufbx::TextureType::File {
        t
    } else {
        t.file_textures.first()?
    };
    let key = format!("#{}:{}", file.element.element_id, texture_ref(file));
    b.texture(&key, || {
        if !file.content.is_empty() {
            return Some(file.content.to_vec());
        }
        if let Some(video) = file.video.as_ref()
            && !video.content.is_empty()
        {
            return Some(video.content.to_vec());
        }
        [
            &file.relative_filename,
            &file.absolute_filename,
            &file.filename,
        ]
        .into_iter()
        .filter(|s| !s.is_empty())
        .find_map(|s| resolver.read(s))
    })
}

/// The texture path as written: the relative file name when present, else the absolute one.
fn texture_ref(t: &ufbx::Texture) -> &str {
    if !t.relative_filename.is_empty() {
        &t.relative_filename
    } else {
        &t.absolute_filename
    }
}

fn to_m4(m: &ufbx::Matrix) -> M4 {
    [
        [m.m00 as f32, m.m10 as f32, m.m20 as f32, 0.0],
        [m.m01 as f32, m.m11 as f32, m.m21 as f32, 0.0],
        [m.m02 as f32, m.m12 as f32, m.m22 as f32, 0.0],
        [m.m03 as f32, m.m13 as f32, m.m23 as f32, 1.0],
    ]
}
