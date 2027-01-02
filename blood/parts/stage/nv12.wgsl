// Each invocation turns two adjacent 2x2 squares of display RGB into
// eight limited-range BT.709 luma bytes and two pairs of chroma bytes.
@group(0) @binding(0) var picture: texture_2d<f32>;
@group(0) @binding(1) var<storage, read_write> pixels: array<u32>;

fn rgb(p: vec2u) -> vec3f { return textureLoad(picture, p, 0).rgb; }
fn y(c: vec3f) -> f32 { return dot(c, vec3f(0.2126, 0.7152, 0.0722)); }
fn uv(c: vec3f) -> vec2f {
    return (c.br - vec2f(y(c))) * vec2f(112.0/0.9278,112.0/0.7874);
}

@compute @workgroup_size(8,8)
fn convert(@builtin(global_invocation_id) id: vec3u) {
    let p = id.xy * vec2u(4,2);
    let size = textureDimensions(picture);
    if any(p >= size) { return; }
    let a = rgb(p);              let b = rgb(p+vec2u(1,0));
    let c = rgb(p+vec2u(2,0));   let d = rgb(p+vec2u(3,0));
    let e = rgb(p+vec2u(0,1));   let f = rgb(p+vec2u(1,1));
    let g = rgb(p+vec2u(2,1));   let h = rgb(p+vec2u(3,1));
    let stride = size.x / 4u;
    let i = p.y * stride + id.x;
    pixels[i] = pack4x8unorm((16.0+219.0*vec4f(y(a),y(b),y(c),y(d)))/255.0);
    pixels[i+stride] = pack4x8unorm((16.0+219.0*vec4f(y(e),y(f),y(g),y(h)))/255.0);
    let chroma = vec4f(uv((a+b+e+f)*0.25),uv((c+d+g+h)*0.25));
    pixels[(size.y+id.y)*stride+id.x] = pack4x8unorm((128.0+chroma)/255.0);
}
