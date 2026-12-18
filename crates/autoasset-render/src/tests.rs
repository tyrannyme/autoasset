use base64::Engine;

use super::*;

/// A unit cube as OBJ, with a red material in a separate .mtl.
const CUBE_OBJ: &str = "mtllib cube.mtl\no Cube\n\
v -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\n\
usemtl Red\n\
f 1 2 3 4\nf 5 8 7 6\nf 1 5 6 2\nf 2 6 7 3\nf 3 7 8 4\nf 5 1 4 8\n";
const CUBE_MTL: &str = "newmtl Red\nKd 1 0 0\n";

fn obj_resolver(rel: &str) -> Option<Vec<u8>> {
    (rel == "cube.mtl").then(|| CUBE_MTL.as_bytes().to_vec())
}

/// A single triangle as .gltf with an embedded data-URI buffer and a green material, placed by a
/// node translation.
fn triangle_gltf(external_buffer: bool) -> (String, Vec<u8>) {
    let mut bin = Vec::new();
    for v in [[0.0f32, 0.0, 0.0], [1.0, 0.0, 0.0], [0.0, 2.0, 0.0]] {
        for c in v {
            bin.extend_from_slice(&c.to_le_bytes());
        }
    }
    let uri = if external_buffer {
        "tri%20data.bin".to_string()
    } else {
        format!(
            "data:application/octet-stream;base64,{}",
            base64::engine::general_purpose::STANDARD.encode(&bin)
        )
    };
    let json = format!(
        r#"{{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],
        "nodes":[{{"mesh":0,"translation":[10,0,0]}}],
        "meshes":[{{"primitives":[{{"attributes":{{"POSITION":0}},"material":0}}]}}],
        "materials":[{{"pbrMetallicRoughness":{{"baseColorFactor":[0,1,0,1]}}}}],
        "buffers":[{{"byteLength":36,"uri":"{uri}"}}],
        "bufferViews":[{{"buffer":0,"byteLength":36}}],
        "accessors":[{{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,2,0]}}]}}"#
    );
    (json, bin)
}

#[test]
fn format_from_ext() {
    assert_eq!(ModelFormat::from_ext("GLB"), Some(ModelFormat::Glb));
    assert_eq!(ModelFormat::from_ext(".fbx"), Some(ModelFormat::Fbx));
    assert_eq!(ModelFormat::from_ext("blend"), None);
}

#[test]
fn inspect_obj() {
    let info = inspect(ModelFormat::Obj, CUBE_OBJ.as_bytes(), &obj_resolver).unwrap();
    assert_eq!(info.triangles, 12);
    assert_eq!(info.vertices, 8);
    assert_eq!(info.materials, 1);
    assert_eq!(info.external_files, vec!["cube.mtl"]);
    assert_eq!(info.bbox_min, [-1.0; 3]);
    assert_eq!(info.bbox_max, [1.0; 3]);
}

#[test]
fn render_obj_uses_mtl_colour() {
    let (info, img) = render(ModelFormat::Obj, CUBE_OBJ.as_bytes(), &obj_resolver, 64).unwrap();
    assert_eq!(info.triangles, 12);
    assert_eq!(img.dimensions(), (64, 64));
    assert_eq!(img.get_pixel(0, 0).0[3], 0, "background is transparent");
    let c = img.get_pixel(32, 32).0;
    assert_eq!(c[3], 255);
    assert!(c[0] > 60 && c[1] < 10 && c[2] < 10, "red cube, got {c:?}");
}

#[test]
fn obj_without_mtl_renders_grey() {
    let (_, img) = render(ModelFormat::Obj, CUBE_OBJ.as_bytes(), &NoResolver, 32).unwrap();
    let c = img.get_pixel(16, 16).0;
    assert!(
        c[3] == 255 && c[0] == c[1] && c[1] == c[2],
        "grey, got {c:?}"
    );
}

#[test]
fn gltf_data_uri_and_node_transform() {
    let (json, _) = triangle_gltf(false);
    let info = inspect(ModelFormat::Gltf, json.as_bytes(), &NoResolver).unwrap();
    assert_eq!(
        (info.triangles, info.vertices, info.meshes, info.materials),
        (1, 3, 1, 1)
    );
    assert_eq!(info.bbox_min, [10.0, 0.0, 0.0]);
    assert_eq!(info.bbox_max, [11.0, 2.0, 0.0]);
    assert!(info.external_files.is_empty());

    let (_, img) = render(ModelFormat::Gltf, json.as_bytes(), &NoResolver, 64).unwrap();
    let opaque: Vec<_> = img.pixels().filter(|p| p.0[3] == 255).collect();
    assert!(opaque.len() > 200, "triangle covers part of the image");
    assert!(
        opaque.iter().all(|p| p.0[1] > p.0[0] && p.0[1] > p.0[2]),
        "green material"
    );
}

#[test]
fn gltf_external_buffer_goes_through_resolver() {
    let (json, bin) = triangle_gltf(true);
    let resolver = move |rel: &str| (rel == "tri data.bin").then(|| bin.clone());
    let info = inspect(ModelFormat::Gltf, json.as_bytes(), &resolver).unwrap();
    assert_eq!(info.external_files, vec!["tri data.bin"]);
    assert_eq!(info.bbox_max, [11.0, 2.0, 0.0]);
    // Missing buffer: counts still come from the JSON, but there is nothing to draw.
    assert!(render(ModelFormat::Gltf, json.as_bytes(), &NoResolver, 32).is_err());
}

#[test]
fn garbage_is_an_error_not_a_panic() {
    let junk: Vec<u8> = (0..4096u32)
        .map(|i| (i.wrapping_mul(2_654_435_761) >> 13) as u8)
        .collect();
    for format in [ModelFormat::Glb, ModelFormat::Gltf, ModelFormat::Fbx] {
        assert!(
            render(format, &junk, &NoResolver, 32).is_err(),
            "{format:?}"
        );
    }
    assert!(
        render(
            ModelFormat::Fbx,
            b"Kaydara FBX Binary  \0\x1a\0",
            &NoResolver,
            32
        )
        .is_err()
    );
    assert!(render(ModelFormat::Obj, b"", &NoResolver, 32).is_err());
    assert!(render(ModelFormat::Obj, CUBE_OBJ.as_bytes(), &NoResolver, 0).is_err());
}

/// A 2×1 PNG: opaque red on the left, fully transparent on the right.
fn red_and_clear_png() -> Vec<u8> {
    let img = image::RgbaImage::from_raw(2, 1, vec![255, 0, 0, 255, 0, 0, 255, 0]).unwrap();
    let mut out = std::io::Cursor::new(Vec::new());
    img.write_to(&mut out, image::ImageFormat::Png).unwrap();
    out.into_inner()
}

/// A quad whose UVs all sit at `u` (0.25 = red texel, 0.75 = transparent texel), textured by
/// `tex.png` through `quad.mtl`.
fn textured_quad(u: f32) -> String {
    format!(
        "mtllib quad.mtl\nv -1 -1 0\nv 1 -1 0\nv 1 1 0\nv -1 1 0\nvt {u} 0.5\nusemtl Tex\nf 1/1 2/1 3/1 4/1\n"
    )
}

fn quad_resolver(
    requests: &std::cell::RefCell<Vec<String>>,
) -> impl Fn(&str) -> Option<Vec<u8>> + '_ {
    move |rel: &str| {
        requests.borrow_mut().push(rel.to_string());
        match rel {
            "quad.mtl" => Some(b"newmtl Tex\nKd 1 1 1\nmap_Kd -s 1 1 1 tex.png\n".to_vec()),
            "tex.png" => Some(red_and_clear_png()),
            _ => None,
        }
    }
}

#[test]
fn obj_texture_is_sampled_and_inspect_never_reads_it() {
    let requests = std::cell::RefCell::new(Vec::new());
    let resolver = quad_resolver(&requests);
    let obj = textured_quad(0.25);

    let info = inspect(ModelFormat::Obj, obj.as_bytes(), &resolver).unwrap();
    assert_eq!(info.textures, vec!["tex.png"]);
    assert!(info.has_uvs);
    assert_eq!(
        *requests.borrow(),
        vec!["quad.mtl"],
        "inspect reads the .mtl but no texture"
    );

    let (_, img) = render(ModelFormat::Obj, obj.as_bytes(), &resolver, 32).unwrap();
    let c = img.get_pixel(16, 16).0;
    assert!(
        c[3] == 255 && c[0] > 100 && c[1] < 10 && c[2] < 10,
        "red texel, got {c:?}"
    );
}

#[test]
fn transparent_texels_are_cut_out() {
    let requests = std::cell::RefCell::new(Vec::new());
    let obj = textured_quad(0.75);
    let (_, img) = render(
        ModelFormat::Obj,
        obj.as_bytes(),
        &quad_resolver(&requests),
        32,
    )
    .unwrap();
    assert!(
        img.pixels().all(|p| p.0[3] == 0),
        "the whole quad samples a clear texel"
    );
}

#[test]
fn texture_cache_gives_the_same_image() {
    let requests = std::cell::RefCell::new(Vec::new());
    let resolver = quad_resolver(&requests);
    let obj = textured_quad(0.25);
    let cache = TextureCache::new(4);
    let (_, a) = render_cached(
        ModelFormat::Obj,
        obj.as_bytes(),
        &resolver,
        32,
        Some(&cache),
    )
    .unwrap();
    let (_, b) = render_cached(
        ModelFormat::Obj,
        obj.as_bytes(),
        &resolver,
        32,
        Some(&cache),
    )
    .unwrap();
    let (_, c) = render(ModelFormat::Obj, obj.as_bytes(), &resolver, 32).unwrap();
    assert_eq!(a, b);
    assert_eq!(a, c);
}

#[test]
fn model_info_round_trips_through_json() {
    let info = inspect(ModelFormat::Obj, CUBE_OBJ.as_bytes(), &obj_resolver).unwrap();
    let back: ModelInfo = serde_json::from_str(&serde_json::to_string(&info).unwrap()).unwrap();
    assert_eq!(back.triangles, 12);
}

#[test]
fn huge_models_are_inspected_but_not_rendered() {
    // Counts come from the accessors, so no buffer data is needed to hit the cap.
    let n = (MAX_RENDER_TRIANGLES + 1) * 3;
    let json = format!(
        r#"{{"asset":{{"version":"2.0"}},"scenes":[{{"nodes":[0]}}],"nodes":[{{"mesh":0}}],
        "meshes":[{{"primitives":[{{"attributes":{{"POSITION":0}}}}]}}],
        "buffers":[{{"byteLength":{len},"uri":"missing.bin"}}],
        "bufferViews":[{{"buffer":0,"byteLength":{len}}}],
        "accessors":[{{"bufferView":0,"componentType":5126,"count":{n},"type":"VEC3","min":[0,0,0],"max":[1,1,1]}}]}}"#,
        len = n * 12
    );
    let info = inspect(ModelFormat::Gltf, json.as_bytes(), &NoResolver).unwrap();
    assert_eq!(info.triangles, MAX_RENDER_TRIANGLES + 1);
    let err = render(ModelFormat::Gltf, json.as_bytes(), &NoResolver, 32).unwrap_err();
    assert!(err.to_string().contains("render cap"), "{err}");
}

#[test]
fn unlinked_texture_named_after_the_material_is_used() {
    let resolver = |rel: &str| match rel {
        "quad.mtl" => Some(b"newmtl Tex\nKd 1 1 1\n".to_vec()),
        "Tex.png" => Some(red_and_clear_png()),
        _ => None,
    };
    let obj = textured_quad(0.25);
    let info = inspect(ModelFormat::Obj, obj.as_bytes(), &resolver).unwrap();
    assert_eq!(info.textures, vec!["Tex.png"]);
    let (_, img) = render(ModelFormat::Obj, obj.as_bytes(), &resolver, 32).unwrap();
    let c = img.get_pixel(16, 16).0;
    assert!(c[0] > 100 && c[1] < 10, "red texel, got {c:?}");
}
