//! Wavefront OBJ + MTL loading with `tobj`. The .mtl files and textures come through the resolver.
//! OBJ has no up-axis convention; Y up is assumed, as most exporters write.

use std::cell::RefCell;
use std::io::Cursor;
use std::path::Path;

use anyhow::{Result, anyhow};

use crate::Resolver;
use crate::math::linear_to_srgb;
use crate::scene::{Builder, Material};

pub fn load(bytes: &[u8], resolver: &dyn Resolver, b: &mut Builder) -> Result<()> {
    // tobj stops at the first line that is not UTF-8 (often a comment in a legacy code page).
    let text = String::from_utf8_lossy(bytes);
    let mtl_refs = RefCell::new(Vec::<String>::new());
    let load_mtl = |path: &Path| -> tobj::MTLLoadResult {
        let rel = path.to_string_lossy().into_owned();
        let data = resolver.read(&rel);
        mtl_refs.borrow_mut().push(rel);
        let data = data.ok_or(tobj::LoadError::OpenFileFailed)?;
        tobj::load_mtl_buf(&mut Cursor::new(String::from_utf8_lossy(&data).as_bytes()))
    };
    let opts = tobj::LoadOptions {
        single_index: true,
        triangulate: true,
        ignore_points: true,
        ignore_lines: true,
    };
    let (models, materials) =
        tobj::load_obj_buf(&mut Cursor::new(text.as_bytes()), &opts, load_mtl)
            .map_err(|e| anyhow!("OBJ: {e}"))?;
    let materials = materials.unwrap_or_default();

    for rel in mtl_refs.into_inner() {
        b.add_external_file(&rel);
    }
    for m in &materials {
        for t in [
            &m.diffuse_texture,
            &m.ambient_texture,
            &m.specular_texture,
            &m.normal_texture,
            &m.shininess_texture,
            &m.dissolve_texture,
        ]
        .into_iter()
        .flatten()
        {
            b.add_texture_ref(texture_path(t));
        }
        if m.diffuse_texture.is_none() && m.dissolve_texture.is_none() {
            b.texture_named(&m.name, resolver);
        }
        for (key, value) in &m.unknown_param {
            if key.starts_with("map_") || key == "bump" || key == "disp" || key == "norm" {
                b.add_texture_ref(texture_path(value));
            }
        }
    }

    let triangles: u64 = models.iter().map(|m| m.mesh.indices.len() as u64 / 3).sum();
    let info = b.info();
    info.meshes = models.len() as u32;
    info.materials = materials.len() as u32;
    info.triangles = triangles;
    info.vertices = text
        .lines()
        .filter(|l| l.trim_start().starts_with("v "))
        .count() as u64;
    info.has_uvs = models.iter().any(|m| !m.mesh.texcoords.is_empty());
    info.has_vertex_colors = models.iter().any(|m| !m.mesh.vertex_color.is_empty());
    b.check_triangle_cap(triangles)?;

    // Blender writes linear colours into Kd; other exporters mostly write display (sRGB) values.
    let linear = text
        .lines()
        .take(5)
        .any(|l| l.starts_with('#') && l.contains("Blender"));
    let mut built: Vec<Option<u32>> = vec![None; materials.len()];
    let mut default_material = None;
    for model in &models {
        let mesh = &model.mesh;
        let material = if !b.geometry {
            0
        } else if let Some(id) = mesh.material_id.filter(|&id| id < materials.len()) {
            match built[id] {
                Some(m) => m,
                None => {
                    let m = material(&materials[id], linear, resolver, b);
                    built[id] = Some(m);
                    m
                }
            }
        } else {
            *default_material.get_or_insert_with(|| b.material(Material::default()))
        };
        b.begin_draw(material);
        let at3 = |v: &[f32], i: usize| v.get(i * 3..i * 3 + 3).map(|s| [s[0], s[1], s[2]]);
        for i in 0..mesh.positions.len() / 3 {
            let p = at3(&mesh.positions, i).unwrap_or_default();
            let n = at3(&mesh.normals, i);
            let uv = mesh
                .texcoords
                .get(i * 2..i * 2 + 2)
                .map(|t| [t[0], 1.0 - t[1]]);
            let c = at3(&mesh.vertex_color, i).map(|c| {
                let u = |x: f32| (x.clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
                [u(c[0]), u(c[1]), u(c[2]), 255]
            });
            b.vertex(p, n, uv, c);
        }
        if b.geometry {
            for t in mesh.indices.as_chunks::<3>().0 {
                b.triangle(t[0], t[1], t[2]);
            }
        }
    }
    Ok(())
}

fn material(m: &tobj::Material, linear: bool, resolver: &dyn Resolver, b: &mut Builder) -> u32 {
    let d = m.diffuse.unwrap_or([0.8; 3]);
    let load = |t: &Option<String>, b: &mut Builder| {
        t.as_deref()
            .map(texture_path)
            .and_then(|path| b.texture(path, || resolver.read(path)))
    };
    let texture = load(&m.diffuse_texture, b);
    let texture = match texture {
        None if m.diffuse_texture.is_none() && m.dissolve_texture.is_none() => {
            b.texture_named(&m.name, resolver)
        }
        t => t,
    };
    // An opacity map (map_d) without a colour map: sample it for alpha only.
    let (texture, alpha_only) = match texture {
        None if m.dissolve_texture.is_some() => (load(&m.dissolve_texture, b), true),
        _ => (texture, false),
    };
    let alpha_cutoff = (m.dissolve_texture.is_some() || b.is_cutout(texture)).then_some(0.5);
    let color = if linear { d.map(linear_to_srgb) } else { d };
    b.material(Material {
        color: [color[0], color[1], color[2], 1.0],
        texture,
        alpha_only,
        alpha_cutoff,
    })
}

/// Strips map options such as `-s 1 1 1` (the file name is the last token after options).
fn texture_path(raw: &str) -> &str {
    let raw = raw.trim();
    if raw.starts_with('-') {
        raw.rsplit(char::is_whitespace).next().unwrap_or(raw)
    } else {
        raw
    }
}
