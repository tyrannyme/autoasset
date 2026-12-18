//! A small z-buffered triangle rasterizer: fixed 3/4 camera fitted to the model, two-sided Lambert
//! shading with a key light and ambient, nearest-texel texturing, alpha test, 2× supersampling.

use anyhow::{Result, bail};
use image::RgbaImage;

use crate::math::{V3, cross, dot, normalize, sub};
use crate::scene::{Material, Scene, Texture};

/// The thumbnail camera: yaw and pitch of the view direction, and the vertical field of view.
pub const YAW_DEG: f32 = 30.0;
pub const PITCH_DEG: f32 = 25.0;
pub const FOV_DEG: f32 = 30.0;
/// Fraction of the image left empty around the model, per side.
const MARGIN: f32 = 0.06;

/// Per-vertex data in screen space.
#[derive(Clone, Copy, Default)]
struct ScreenVertex {
    x: f32,
    y: f32,
    /// 1 / view depth: larger is closer, and interpolates linearly in screen space.
    inv_w: f32,
}

pub fn render(scene: &Scene, size: u32) -> Result<RgbaImage> {
    if scene.indices.is_empty() {
        bail!("model has no triangles to render");
    }
    let ss: u32 = if size <= 1024 { 2 } else { 1 };
    let dim = (size * ss) as usize;

    // Camera basis: looking at the model from front-right-above (glTF models face +Z).
    let (yaw, pitch) = (YAW_DEG.to_radians(), PITCH_DEG.to_radians());
    let back = [
        pitch.cos() * yaw.sin(),
        pitch.sin(),
        pitch.cos() * yaw.cos(),
    ];
    let right = normalize(cross([0.0, 1.0, 0.0], back));
    let up = cross(back, right);
    let lo = scene.info.bbox_min;
    let hi = scene.info.bbox_max;
    let center = [
        (lo[0] + hi[0]) * 0.5,
        (lo[1] + hi[1]) * 0.5,
        (lo[2] + hi[2]) * 0.5,
    ];
    let radius = (dot(sub(hi, lo), sub(hi, lo)).sqrt() * 0.5).max(1e-6);

    // View space (relative to the bbox centre) and the camera distance that fits every vertex.
    let tan = (FOV_DEG.to_radians() * 0.5).tan();
    let view: Vec<V3> = scene
        .positions
        .iter()
        .map(|&p| {
            let d = sub(p, center);
            [dot(d, right), dot(d, up), dot(d, back)]
        })
        .collect();
    let mut dist = radius * 0.01;
    for v in &view {
        dist = dist
            .max(v[2] + v[0].abs().max(v[1].abs()) / tan)
            .max(v[2] + radius * 0.01);
    }

    // Project, then fit the projected extent into the image with a margin (a 2D zoom and pan).
    let mut screen: Vec<ScreenVertex> = view
        .iter()
        .map(|v| {
            let inv_w = 1.0 / (dist - v[2]);
            ScreenVertex {
                x: v[0] * inv_w,
                y: v[1] * inv_w,
                inv_w,
            }
        })
        .collect();
    let (mut min_x, mut min_y, mut max_x, mut max_y) = (f32::MAX, f32::MAX, f32::MIN, f32::MIN);
    for s in &screen {
        min_x = min_x.min(s.x);
        max_x = max_x.max(s.x);
        min_y = min_y.min(s.y);
        max_y = max_y.max(s.y);
    }
    let extent = (max_x - min_x).max(max_y - min_y).max(1e-12);
    let scale = dim as f32 * (1.0 - 2.0 * MARGIN) / extent;
    let (cx, cy) = ((min_x + max_x) * 0.5, (min_y + max_y) * 0.5);
    let half = dim as f32 * 0.5;
    for s in &mut screen {
        s.x = (s.x - cx) * scale + half;
        s.y = half - (s.y - cy) * scale;
    }

    // Normals into view space.
    let normals: Vec<V3> = scene
        .normals
        .iter()
        .map(|&n| [dot(n, right), dot(n, up), dot(n, back)])
        .collect();
    let world_up = [0.0, up[1], back[1]];
    let lights = Lights {
        key: normalize([-0.45, 0.7, 0.55]),
        fill: normalize([0.7, 0.1, 0.3]),
        world_up,
    };

    // Pass 1: visibility. Each pixel keeps the nearest triangle (alpha-tested where needed).
    let mut depth = vec![0f32; dim * dim];
    let mut ids = vec![NONE; dim * dim];
    for draw in &scene.draws {
        let Some(mat) = scene.materials.get(draw.material as usize) else {
            continue;
        };
        let tex = mat
            .texture
            .and_then(|t| scene.textures.get(t as usize))
            .map(|t| &**t);
        let first_tri = draw.first / 3;
        for k in 0..draw.count / 3 {
            let tri = first_tri + k;
            let Some(idx) = tri_indices(scene, tri) else {
                continue;
            };
            let sv = idx.map(|i| screen[i]);
            let cutout = mat.alpha_cutoff.map(|cutoff| (cutoff, idx, tex));
            raster_tri(sv, tri, cutout, mat, scene, dim, &mut depth, &mut ids);
        }
    }

    // Pass 2: shade each covered pixel once.
    let camera = [0.0, 0.0, dist];
    let mut color = vec![[0u8; 4]; dim * dim];
    let mut draw_ix = 0usize;
    let mut cur: Option<Setup> = None;
    for (px, &tri) in ids.iter().enumerate() {
        if tri == NONE {
            continue;
        }
        // Consecutive pixels mostly hit the same triangle: set it up once.
        if cur.as_ref().is_none_or(|c| c.tri != tri) {
            let first = tri * 3;
            if !scene
                .draws
                .get(draw_ix)
                .is_some_and(|d| first >= d.first && first < d.first + d.count)
            {
                draw_ix = scene.draws.partition_point(|d| d.first + d.count <= first);
            }
            let Some(mat) = scene
                .draws
                .get(draw_ix)
                .and_then(|d| scene.materials.get(d.material as usize))
            else {
                continue;
            };
            let Some(idx) = tri_indices(scene, tri) else {
                continue;
            };
            let v = idx.map(|i| view[i]);
            let mut face_n = normalize(cross(sub(v[1], v[0]), sub(v[2], v[0])));
            if dot(face_n, sub(camera, v[0])) < 0.0 {
                face_n = [-face_n[0], -face_n[1], -face_n[2]];
            }
            let ns = idx.map(|i| normals[i]);
            cur = Some(Setup {
                tri,
                idx,
                sv: idx.map(|i| screen[i]),
                mat,
                tex: mat
                    .texture
                    .and_then(|t| scene.textures.get(t as usize))
                    .map(|t| &**t),
                face_n,
                flat: ns.contains(&[0.0; 3]),
                ns,
            });
        }
        let Some(t) = cur.as_ref() else { continue };
        let (x, y) = ((px % dim) as f32 + 0.5, (px / dim) as f32 + 0.5);
        let w = weights(t.sv, x, y);
        let albedo = albedo(&w, t.mat, t.tex, scene, t.idx);
        let n = if t.flat {
            t.face_n
        } else {
            let ns = &t.ns;
            let n = normalize([
                w[0] * ns[0][0] + w[1] * ns[1][0] + w[2] * ns[2][0],
                w[0] * ns[0][1] + w[1] * ns[1][1] + w[2] * ns[2][1],
                w[0] * ns[0][2] + w[1] * ns[1][2] + w[2] * ns[2][2],
            ]);
            // Two-sided: turn the normal towards the camera, like the face.
            if dot(n, t.face_n) < 0.0 {
                [-n[0], -n[1], -n[2]]
            } else {
                n
            }
        };
        let sky = 0.5 + 0.5 * dot(n, lights.world_up);
        let light = 0.30
            + 0.14 * sky
            + 0.62 * dot(n, lights.key).max(0.0)
            + 0.12 * dot(n, lights.fill).max(0.0);
        let to8 = |c: f32| ((c * light).clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
        color[px] = [to8(albedo[0]), to8(albedo[1]), to8(albedo[2]), 255];
    }

    Ok(downsample(&color, dim, ss as usize, size))
}

const NONE: u32 = u32::MAX;

/// Per-triangle shading setup, reused across the triangle's pixels.
struct Setup<'a> {
    tri: u32,
    idx: [usize; 3],
    sv: [ScreenVertex; 3],
    mat: &'a Material,
    tex: Option<&'a Texture>,
    face_n: V3,
    ns: [V3; 3],
    flat: bool,
}

struct Lights {
    key: V3,
    fill: V3,
    world_up: V3,
}

fn tri_indices(scene: &Scene, tri: u32) -> Option<[usize; 3]> {
    let t = scene.indices.get(tri as usize * 3..tri as usize * 3 + 3)?;
    let idx = [t[0] as usize, t[1] as usize, t[2] as usize];
    idx.iter()
        .all(|&i| i < scene.positions.len())
        .then_some(idx)
}

/// Perspective-correct barycentric weights of pixel centre (x, y).
#[inline]
fn weights(sv: [ScreenVertex; 3], x: f32, y: f32) -> [f32; 3] {
    let [a, b, c] = sv;
    let area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    let e = [edge(b, c, x, y), edge(c, a, x, y), edge(a, b, x, y)];
    let p = [
        e[0] / area * a.inv_w,
        e[1] / area * b.inv_w,
        e[2] / area * c.inv_w,
    ];
    let k = 1.0 / (p[0] + p[1] + p[2]);
    [p[0] * k, p[1] * k, p[2] * k]
}

#[inline]
fn edge(p: ScreenVertex, q: ScreenVertex, x: f32, y: f32) -> f32 {
    (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x)
}

/// Material colour × base colour texture × vertex colour, sRGB 0..1.
#[inline]
fn albedo(
    w: &[f32; 3],
    mat: &Material,
    tex: Option<&Texture>,
    scene: &Scene,
    idx: [usize; 3],
) -> [f32; 4] {
    let mut rgba = mat.color;
    if let Some(tex) = tex {
        let uvs = idx.map(|i| scene.uvs[i]);
        let u = w[0] * uvs[0][0] + w[1] * uvs[1][0] + w[2] * uvs[2][0];
        let v = w[0] * uvs[0][1] + w[1] * uvs[1][1] + w[2] * uvs[2][1];
        let tx = (((u - u.floor()) * tex.width as f32) as usize).min(tex.width as usize - 1);
        let ty = (((v - v.floor()) * tex.height as f32) as usize).min(tex.height as usize - 1);
        let t = tex.pixels[ty * tex.width as usize + tx];
        if mat.alpha_only {
            // Opacity maps carry coverage in alpha, or in grey levels when they have no alpha.
            rgba[3] *= if tex.cutout { t[3] } else { t[0] } as f32 * (1.0 / 255.0);
        } else {
            for (c, t) in rgba.iter_mut().zip(t) {
                *c *= t as f32 * (1.0 / 255.0);
            }
        }
    }
    let cols = idx.map(|i| scene.colors[i]);
    if cols != [[255; 4]; 3] {
        for (ch, c) in rgba.iter_mut().enumerate() {
            let v =
                w[0] * cols[0][ch] as f32 + w[1] * cols[1][ch] as f32 + w[2] * cols[2][ch] as f32;
            *c *= v * (1.0 / 255.0);
        }
    }
    rgba
}

/// Rasterizes one triangle into the depth and triangle-id buffers. Winding doesn't matter.
#[allow(clippy::too_many_arguments)]
fn raster_tri(
    sv: [ScreenVertex; 3],
    tri: u32,
    cutout: Option<(f32, [usize; 3], Option<&Texture>)>,
    mat: &Material,
    scene: &Scene,
    dim: usize,
    depth: &mut [f32],
    ids: &mut [u32],
) {
    let [a, mut b, mut c] = sv;
    let mut area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if !area.is_finite() || area.abs() < 1e-12 {
        return;
    }
    if area < 0.0 {
        std::mem::swap(&mut b, &mut c);
        area = -area;
    }
    let min_x = a.x.min(b.x).min(c.x).floor().max(0.0) as usize;
    let min_y = a.y.min(b.y).min(c.y).floor().max(0.0) as usize;
    let max_x = (a.x.max(b.x).max(c.x).ceil() as isize).min(dim as isize - 1);
    let max_y = (a.y.max(b.y).max(c.y).ceil() as isize).min(dim as isize - 1);
    if max_x < min_x as isize || max_y < min_y as isize {
        return;
    }
    let (max_x, max_y) = (max_x as usize, max_y as usize);
    let inv_area = 1.0 / area;
    let ws = [a.inv_w * inv_area, b.inv_w * inv_area, c.inv_w * inv_area];

    let (sx, sy) = (min_x as f32 + 0.5, min_y as f32 + 0.5);
    let mut row = [edge(b, c, sx, sy), edge(c, a, sx, sy), edge(a, b, sx, sy)];
    let dx = [b.y - c.y, c.y - a.y, a.y - b.y];
    let dy = [c.x - b.x, a.x - c.x, b.x - a.x];
    let span_w = (max_x - min_x) as f32;
    for y in min_y..=max_y {
        // The x range where all three edge functions are non-negative, widened by a pixel for rounding;
        // the per-pixel test below stays exact.
        let (mut lo, mut hi) = (0.0f32, span_w);
        for i in 0..3 {
            if dx[i] > 0.0 {
                lo = lo.max(-row[i] / dx[i]);
            } else if dx[i] < 0.0 {
                hi = hi.min(row[i] / -dx[i]);
            } else if row[i] < 0.0 {
                hi = -1.0;
            }
        }
        if lo <= hi + 1.0 {
            let x0 = (lo.floor() - 1.0).max(0.0) as usize;
            let x1 = ((hi.ceil() + 1.0).min(span_w)) as usize;
            let line = y * dim + min_x;
            for i in x0..=x1 {
                let fx = i as f32;
                let e = [
                    row[0] + dx[0] * fx,
                    row[1] + dx[1] * fx,
                    row[2] + dx[2] * fx,
                ];
                if e[0] < 0.0 || e[1] < 0.0 || e[2] < 0.0 {
                    continue;
                }
                let inv_w = e[0] * ws[0] + e[1] * ws[1] + e[2] * ws[2];
                let px = line + i;
                if inv_w > depth[px] {
                    let visible = match cutout {
                        None => true,
                        Some((cutoff, idx, tex)) => {
                            let w = weights(sv, (min_x + i) as f32 + 0.5, y as f32 + 0.5);
                            albedo(&w, mat, tex, scene, idx)[3] >= cutoff
                        }
                    };
                    if visible {
                        depth[px] = inv_w;
                        ids[px] = tri;
                    }
                }
            }
        }
        row[0] += dy[0];
        row[1] += dy[1];
        row[2] += dy[2];
    }
}

/// Box-filters the supersampled buffer down to `size`, weighting colour by coverage.
fn downsample(color: &[[u8; 4]], dim: usize, ss: usize, size: u32) -> RgbaImage {
    let size = size as usize;
    let mut out = RgbaImage::new(size as u32, size as u32);
    let n = (ss * ss) as u32;
    for (i, px) in out.pixels_mut().enumerate() {
        let (ox, oy) = (i % size, i / size);
        let (mut r, mut g, mut b, mut a) = (0u32, 0u32, 0u32, 0u32);
        for sy in 0..ss {
            let row = (oy * ss + sy) * dim + ox * ss;
            for c in &color[row..row + ss] {
                let ca = c[3] as u32;
                r += c[0] as u32 * ca;
                g += c[1] as u32 * ca;
                b += c[2] as u32 * ca;
                a += ca;
            }
        }
        if let (Some(r), Some(g), Some(b)) = (r.checked_div(a), g.checked_div(a), b.checked_div(a))
        {
            px.0 = [r as u8, g as u8, b as u8, (a / n) as u8];
        }
    }
    out
}
