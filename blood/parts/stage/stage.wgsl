// The stage: one soft sun with a wide shadow, a small bright room for the shine, a quiet ground.
// The light model (GGX with energy compensation, prefiltered room, variance shadows, neutral tone
// curve) follows three.js r185, MIT. See THIRD_PARTY.md.
struct View {
  look: mat4x4f, unlook: mat4x4f, turn: mat4x4f, sun: mat4x4f,
  eye: vec3f, bias: f32,          // where the camera is; how far a point steps out along its normal before the shadow test
  to_sun: vec3f, room: f32,       // strength of the room's light
  sky: vec3f, shade: f32,         // light from above; how dark the shadow on the ground is
  earth: vec3f, ground: f32,      // light from below; height of the ground
  sunlight: vec3f, near: f32,     // near: grey of the ground under the light
  middle: vec2f, radius: f32, far: f32, // far: grey of the ground far away
  size: vec2f, step: f32, reach: f32,   // step: width of a grid square; reach: how far the grid shows
  ink: vec3f, grid: f32,
  soft: f32, crisp: f32, exposure: f32, slack: f32, // soft, crisp: width of the shadow's edge, of either kind; slack: how much nearer the shadow test is
  forward: vec3f, flat_view: f32, // the way a flat camera looks, and whether it is one
  top: vec3f, back: f32,          // back: 0 the ground, 1 one colour, 2 a sky from top to low, 3 nothing
  low: vec3f, suns: f32,          // suns: how many of the many lights of a fine picture are the sun, the rest are the sky
  fog: vec3f, thick: f32,         // thick: 0 for none
}
struct Item { place: mat4x4f, square: mat4x4f, tint: vec4f } // tint.a: opacity of a handle, strength of an outline
struct Skin { base: vec4f, glow: vec3f, rough: f32, metal: f32, cut: f32, bump: f32, two: f32, line: vec4f, hidden: vec4f } // hidden.x: how much of the red of rough_map counts, as light that corners keep out
@group(0) @binding(0) var<uniform> v: View;
@group(0) @binding(1) var<storage, read> items: array<Item>;
@group(0) @binding(2) var room_map: texture_2d<f32>;
@group(0) @binding(3) var fresnel: texture_2d<f32>;
@group(0) @binding(4) var smooth_edge: sampler;
@group(1) @binding(0) var soft_map: texture_2d<f32>;
@group(1) @binding(1) var hard_map: texture_depth_2d;
@group(1) @binding(2) var compare: sampler_comparison;
@group(2) @binding(0) var<uniform> skin: Skin;
@group(2) @binding(1) var paint: sampler;
@group(2) @binding(2) var base_map: texture_2d<f32>;
@group(2) @binding(3) var rough_map: texture_2d<f32>;
@group(2) @binding(4) var bump_map: texture_2d<f32>;
@group(2) @binding(5) var glow_map: texture_2d<f32>;
const PI = 3.141592653589793;

struct Corner { @location(0) at: vec3f, @location(1) normal: vec3f, @location(2) uv: vec2f, @location(3) color: vec4f }
struct Bit { @builtin(position) @invariant px: vec4f, @location(0) at: vec3f, @location(1) normal: vec3f, @location(2) uv: vec2f, @location(3) lit: vec3f, @location(4) color: vec4f }
fn sunward(p: vec3f, n: vec3f) -> vec3f {
  let q = v.sun * vec4f(p + n * v.bias, 1.0);
  return vec3f(q.x * 0.5 + 0.5, 0.5 - q.y * 0.5, q.z);
}
fn placed(c: Corner, i: u32) -> Bit {
  let p = items[i].place * vec4f(c.at, 1.0);
  let n = normalize((items[i].square * vec4f(c.normal, 0.0)).xyz);
  var o: Bit;
  o.px = v.look * p; o.at = p.xyz; o.normal = n; o.uv = c.uv; o.color = vec4f(c.color.rgb * items[i].tint.rgb, c.color.a * items[i].tint.a);
  o.lit = sunward(p.xyz, n);
  return o;
}
@vertex fn body_vs(c: Corner, @builtin(instance_index) i: u32) -> Bit { return placed(c, i); }
@vertex fn cast_vs(@location(0) at: vec3f, @builtin(instance_index) i: u32) -> @builtin(position) vec4f {
  return v.sun * items[i].place * vec4f(at, 1.0);
}
@vertex fn cut_vs(c: Corner, @builtin(instance_index) i: u32) -> Bit {
  var o = placed(c, i); o.px = v.sun * vec4f(o.at, 1.0); return o;
}
@fragment fn cut_fs(b: Bit) { if (textureSample(base_map, paint, b.uv).a * skin.base.a * b.color.a < skin.cut) { discard; } }

// ---- shadows
@vertex fn page_vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  return vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 1.0, 1.0);
}
@group(1) @binding(1) var hard_far: texture_2d<f32>; // hard_map read as plain numbers: OpenGL can do it no other way
const TAPS = 25;
@fragment fn down_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  let last = vec2i(textureDimensions(hard_far)) - 1;
  var mean = 0.0; var square = 0.0;
  for (var i = 0; i < TAPS; i++) {
    let o = (-1.0 + f32(i) * 2.0 / f32(TAPS - 1)) * v.soft;
    let d = textureLoad(hard_far, clamp(vec2i(floor(px.xy + vec2f(0.0, o))), vec2i(0), last), 0).r;
    mean += d; square += d * d;
  }
  mean /= f32(TAPS); square /= f32(TAPS);
  return vec4f(mean, sqrt(max(0.0, square - mean * mean)), 0.0, 1.0);
}
@fragment fn across_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  let size = vec2f(textureDimensions(soft_map));
  var mean = 0.0; var square = 0.0;
  for (var i = 0; i < TAPS; i++) {
    let o = (-1.0 + f32(i) * 2.0 / f32(TAPS - 1)) * v.soft;
    let d = textureSampleLevel(soft_map, smooth_edge, (px.xy + vec2f(o, 0.0)) / size, 0.0).rg;
    mean += d.x; square += d.y * d.y + d.x * d.x;
  }
  mean /= f32(TAPS); square /= f32(TAPS);
  return vec4f(mean, sqrt(max(0.0, square - mean * mean)), 0.0, 1.0);
}
fn noise(p: vec2f) -> f32 { return fract(52.9829189 * fract(dot(p, vec2f(0.06711056, 0.00583715)))); }
fn sunlit(at: vec3f, px: vec2f) -> f32 {
  let z = at.z - v.slack;
  if (any(at.xy < vec2f(0.0)) || any(at.xy > vec2f(1.0)) || z > 1.0) { return 1.0; }
  if (v.crisp > 0.0) {
    let r = v.crisp / f32(textureDimensions(hard_map).x); let turn = noise(vec2f(px.x, v.size.y - px.y)) * 2.0 * PI;
    var s = 0.0;
    for (var i = 0; i < 5; i++) {
      let a = f32(i) * 2.399963229728653 + turn; let o = vec2f(cos(a), -sin(a)) * sqrt((f32(i) + 0.5) / 5.0) * r;
      s += textureSampleCompareLevel(hard_map, compare, at.xy + o, z);
    }
    return s * 0.2;
  }
  let d = textureSampleLevel(soft_map, smooth_edge, at.xy, 0.0).rg;
  if (z <= d.x) { return 1.0; }
  let spread = max(d.y * d.y, 0.0000001); let off = z - d.x;
  return clamp((spread / (spread + off * off) - 0.3) / 0.65, 0.0, 1.0);
}

// ---- a fine picture: the sun as many small suns over its disc, the sky as lights from all over it, each with its own shadow.
// Each has two maps: a sharp one of what the camera looks at, and a coarse one of everything.
struct Lamp { near: mat4x4f, wide: mat4x4f, dir: vec3f, near_step: f32, middle: vec3f, wide_step: f32, reach: f32, a: f32, b: f32, c: f32 }
@group(1) @binding(3) var big: texture_depth_2d_array;
@group(1) @binding(4) var small: texture_depth_2d_array;
@group(1) @binding(5) var<storage, read> lamps: array<Lamp>;
struct Lit { sun: f32, sky: f32 } // how much of the sun and of the sky reaches a point
fn reached(m: texture_depth_2d_array, layer: u32, at: mat4x4f, p: vec3f, turn: f32) -> f32 {
  let q = at * vec4f(p, 1.0); let uv = vec2f(q.x * 0.5 + 0.5, 0.5 - q.y * 0.5);
  if (any(uv < vec2f(0.0)) || any(uv > vec2f(1.0)) || q.z > 1.0) { return 1.0; }
  let r = vec2f(cos(turn), sin(turn)) * 0.9 / f32(textureDimensions(m).x); let s = vec2f(-r.y, r.x);
  return 0.25 * (textureSampleCompareLevel(m, compare, uv + r, layer, q.z) + textureSampleCompareLevel(m, compare, uv - r, layer, q.z)
    + textureSampleCompareLevel(m, compare, uv + s, layer, q.z) + textureSampleCompareLevel(m, compare, uv - s, layer, q.z));
}
fn many(p: vec3f, n: vec3f) -> Lit {
  let all = arrayLength(&lamps); let suns = u32(v.suns);
  let far = smoothstep(0.8, 0.97, distance(p, lamps[0].middle) / lamps[0].reach);
  var sun = 0.0; var sky = 0.0; var whole = 0.0001;
  for (var i = 0u; i < all; i++) {
    let is_sun = i < suns; let w = dot(n, lamps[i].dir); if (w <= 0.0) { continue; }
    let turn = f32(i) * 2.4; var s = 0.0;
    if (far < 1.0) {
      let q = p + n * lamps[i].near_step;
      if (is_sun) { s += (1.0 - far) * reached(big, i, lamps[i].near, q, turn); } else { s += (1.0 - far) * reached(small, i, lamps[i].near, q, turn); }
    }
    if (far > 0.0) { s += far * reached(small, all + i, lamps[i].wide, p + n * lamps[i].wide_step, turn); }
    if (is_sun) { sun += s; } else { sky += s * w; whole += w; }
  }
  return Lit(sun / v.suns, sky / whole);
}

// ---- the room's light, kept as a stack of ever softer cube faces on one sheet
const TOP = 7.0;
fn sheet(d: vec3f, level: f32) -> f32 {
  let a = abs(d); var face: f32; var uv: vec2f;
  if (a.x > a.z && a.x > a.y) { if (d.x > 0.0) { face = 0.0; uv = vec2f(d.z, d.y) / a.x; } else { face = 3.0; uv = vec2f(-d.z, d.y) / a.x; } }
  else if (a.z >= a.x && a.z > a.y) { if (d.z > 0.0) { face = 2.0; uv = vec2f(-d.x, d.y) / a.z; } else { face = 5.0; uv = vec2f(d.x, d.y) / a.z; } }
  else { if (d.y > 0.0) { face = 1.0; uv = vec2f(-d.x, -d.z) / a.y; } else { face = 4.0; uv = vec2f(-d.x, d.z) / a.y; } }
  let extra = max(4.0 - level, 0.0); let size = exp2(max(level, 4.0));
  var p = 0.5 * (uv + 1.0) * (size - 2.0) + 1.0;
  if (face > 2.0) { p.y += size; face -= 3.0; }
  p.x += face * size + extra * 48.0; p.y += 4.0 * (exp2(TOP) - size);
  return textureSampleLevel(room_map, smooth_edge, p / vec2f(384.0, 512.0), 0.0).r;
}
fn room_light(d: vec3f, rough: f32) -> f32 {
  var m: f32;
  if (rough >= 0.8) { m = (1.0 - rough) / 0.2 - 2.0; }
  else if (rough >= 0.4) { m = (0.8 - rough) * 3.0 / 0.4 - 1.0; }
  else if (rough >= 0.305) { m = (0.4 - rough) / 0.095 + 2.0; }
  else if (rough >= 0.21) { m = (0.305 - rough) / 0.095 + 3.0; }
  else { m = -2.0 * log2(1.16 * rough); }
  m = clamp(m, -2.0, TOP); let f = floor(m);
  return mix(sheet(d, f), sheet(d, min(f + 1.0, TOP)), m - f) * v.room;
}
fn split(rough: f32, facing: f32) -> vec2f { return textureSampleLevel(fresnel, smooth_edge, vec2f(rough, facing), 0.0).rg; }

struct Bounce { once: vec3f, more: vec3f }
fn bounce(f0: vec3f, fab: vec2f) -> Bounce {
  let once = f0 * fab.x + fab.y; let lost = 1.0 - fab.x - fab.y;
  let mean = f0 + (1.0 - f0) * 0.047619;
  return Bounce(once, once * mean / (1.0 - lost * mean) * lost);
}
fn neutral(c0: vec3f) -> vec3f {
  let x = min(c0.r, min(c0.g, c0.b));
  let c = c0 - select(0.04, x - 6.25 * x * x, x < 0.08);
  let peak = max(c.r, max(c.g, c.b));
  if (peak < 0.76) { return c; }
  let d = 0.24; let next = 1.0 - d * d / (peak + d - 0.76);
  return mix(c * next / peak, vec3f(next), 1.0 - 1.0 / (0.15 * (peak - next) + 1.0));
}
fn shown(c: vec3f) -> vec3f {
  let k = clamp(c, vec3f(0.0), vec3f(1.0));
  return select(1.055 * pow(k, vec3f(0.41666)) - 0.055, k * 12.92, k <= vec3f(0.0031308));
}
// Things fade into the fog with the square of how deep they are in the picture. It lies over the finished colour, as in the picked window.
fn fogged(c: vec3f, at: vec3f) -> vec3f { let d = dot(at - v.eye, v.forward) * v.thick; return mix(shown(v.fog), c, exp(-d * d)); }
fn dull_light(n: vec3f, lit: Lit) -> vec3f {
  return (mix(v.earth, v.sky * lit.sky, 0.5 * n.y + 0.5) + saturate(dot(n, v.to_sun)) * v.sunlight * lit.sun) / PI + room_light(n, 1.0) * mix(1.0, lit.sky, 0.5 * n.y + 0.5);
}
@fragment fn body_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f { return body(b, front, Lit(sunlit(b.lit, b.px.xy), 1.0)); }
@fragment fn body_fine_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  return body(b, front, many(b.at, normalize(b.normal) * select(1.0, -1.0, !front && skin.two > 0.0)));
}
fn body(b: Bit, front: bool, lit: Lit) -> vec4f {
  let base = textureSample(base_map, paint, b.uv) * skin.base * b.color;
  let orm = textureSample(rough_map, paint, b.uv);
  let glow = textureSample(glow_map, paint, b.uv).rgb * skin.glow;
  let bent = textureSample(bump_map, paint, b.uv).xyz * 2.0 - 1.0;
  let dx = dpdx(b.at); let dy = -dpdy(b.at); let ux = dpdx(b.uv); let uy = -dpdy(b.uv);
  if (base.a < skin.cut) { discard; }
  let turn = mat3x3f(v.turn[0].xyz, v.turn[1].xyz, v.turn[2].xyz);
  let side = select(1.0, -1.0, !front && skin.two > 0.0);
  let flat_n = normalize(b.normal) * side;
  let seen = turn * flat_n; let edge = max(abs(dpdx(seen)), abs(dpdy(seen)));
  var n = flat_n;
  if (skin.bump > 0.0) {
    let p = cross(dy, n); let q = cross(n, dx);
    let t = p * ux.x + q * uy.x; let u = p * ux.y + q * uy.y;
    let det = max(dot(t, t), dot(u, u));
    if (det > 0.0) { let k = inverseSqrt(det); n = normalize(t * k * bent.x * skin.bump + u * k * bent.y * skin.bump + n * bent.z); }
  }
  if (skin.metal < 0.0) { return vec4f(fogged(shown(neutral(dull_light(n, lit) * base.rgb * v.exposure)), b.at), 1.0); }
  let metal = skin.metal * orm.b;
  let rough = min(max(skin.rough * orm.g, 0.0525) + max(max(edge.x, edge.y), edge.z), 1.0);
  let away = normalize(select(v.eye - b.at, -v.forward, v.flat_view > 0.0)); let facing = saturate(dot(n, away));
  let dull = base.rgb * (1.0 - metal); let f0 = mix(vec3f(0.04), base.rgb, metal);
  let fab = split(rough, facing);
  // sun
  let l = v.to_sun; let nl = saturate(dot(n, l)); let h = normalize(l + away);
  let nh = saturate(dot(n, h)); let vh = saturate(dot(away, h));
  let a = rough * rough; let a2 = a * a;
  let kick = exp2((-5.55473 * vh - 6.98316) * vh);
  let vis = 0.5 / max(nl * sqrt(a2 + (1.0 - a2) * facing * facing) + facing * sqrt(a2 + (1.0 - a2) * nl * nl), 1e-6);
  let den = nh * nh * (a2 - 1.0) + 1.0;
  let fal = split(rough, nl); let lost = (1.0 - fab.x - fab.y) * (1.0 - fal.x - fal.y);
  let mean = f0 + (1.0 - f0) * 0.047619;
  let shine = (f0 * (1.0 - kick) + kick) * vis * a2 / (PI * den * den)
    + (f0 * fab.x + fab.y) * (f0 * fal.x + fal.y) * mean / (1.0 - lost * mean + 1e-6) * lost;
  let sun = nl * v.sunlight * lit.sun;
  var c = sun * (shine + dull / PI);
  // sky and earth, then the room. Corners keep out both, but not the sun
  let seen_sky = mix(1.0, lit.sky, 0.5 * n.y + 0.5); let open = ((orm.r - 1.0) * skin.hidden.x + 1.0) * seen_sky;
  let open_shine = saturate(pow(facing + open, exp2(-16.0 * rough - 1.0)) - 1.0 + open);
  c += mix(v.earth, v.sky * lit.sky, 0.5 * n.y + 0.5) * dull / PI * ((orm.r - 1.0) * skin.hidden.x + 1.0);
  let r = normalize(mix(reflect(-away, n), n, rough * rough * rough * rough));
  let near = room_light(r, rough); let around = room_light(n, 1.0);
  let plain = bounce(vec3f(0.04), fab); let metallic = bounce(base.rgb, fab);
  c += (near * mix(plain.once, metallic.once, metal) + around * mix(plain.more, metallic.more, metal)) * open_shine;
  c += dull * (1.0 - plain.once - plain.more) * around * open + glow;
  return vec4f(fogged(shown(neutral(c * v.exposure)), b.at), select(1.0, base.a, skin.cut < 0.0));
}

@fragment fn first_fs() {}

// ---- the ground
struct Page { @builtin(position) px: vec4f, @location(0) ray: vec3f }
@vertex fn back_vs(@builtin(vertex_index) i: u32) -> Page {
  let p = vec2f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0);
  let q = v.unlook * vec4f(p, 1.0, 1.0);
  return Page(vec4f(p, 1.0, 1.0), select(q.xyz / q.w - v.eye, v.forward, v.flat_view > 0.0));
}
@fragment fn back_fs(p: Page) -> @location(0) vec4f {
  if (v.back > 2.5) { return vec4f(0.0); } // nothing: the picture is cut out
  if (v.back > 0.0) { return vec4f(shown(mix(v.low, v.top, select(1.0, smoothstep(-0.02, 0.55, normalize(p.ray).y), v.back > 1.0))), 1.0); }
  let h = v.eye.y - v.ground; var k = 0.0;
  if (h > 0.0 && p.ray.y < 0.0) {
    let q = ((v.eye - p.ray * h / p.ray.y).xz - v.middle) / v.radius - vec2f(0.25, -0.3); let l = dot(q, q);
    k = 0.62 * exp(-l * 0.2) + 0.38 * exp(-l * 0.03);
  }
  let grain = fract(sin(dot(vec2f(p.px.x, v.size.y - p.px.y), vec2f(12.9898, 78.233))) * 43758.5453) - 0.5;
  return vec4f(vec3f(mix(v.far, v.near, k) + grain / 255.0), 1.0);
}
struct Floor { @builtin(position) px: vec4f, @location(0) at: vec3f, @location(1) lit: vec3f }
fn floor_at(i: u32) -> vec3f {
  let c = array(vec2f(-1.0, -1.0), vec2f(1.0, -1.0), vec2f(-1.0, 1.0), vec2f(1.0, -1.0), vec2f(1.0, 1.0), vec2f(-1.0, 1.0))[i % 6u];
  let q = v.middle + c * v.radius * select(15.0, 20.0, i > 5u); return vec3f(q.x, v.ground, q.y);
}
@vertex fn floor_vs(@builtin(vertex_index) i: u32) -> Floor {
  let p = floor_at(i); return Floor(v.look * vec4f(p, 1.0), p, sunward(p, vec3f(0.0, 1.0, 0.0)));
}
// the ground is in its own shadow map: that is what gives the shadow its wide, even edge
@vertex fn floor_cast_vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { return v.sun * vec4f(floor_at(i), 1.0); }
@fragment fn floor_fs(p: Floor) -> @location(0) vec4f { return vec4f(fogged(vec3f(0.0), p.at), v.shade * (1.0 - sunlit(p.lit, p.px.xy))); }
@fragment fn floor_fine_fs(p: Floor) -> @location(0) vec4f { let l = many(p.at, vec3f(0.0, 1.0, 0.0)); return vec4f(fogged(vec3f(0.0), p.at), 1.0 - (1.0 - v.shade * (1.0 - l.sun)) * mix(1.0, l.sky, 0.6)); }
fn rule(q: vec2f, s: f32) -> f32 {
  let g = q / s; let d = fwidth(g); let a = abs(fract(g - 0.5) - 0.5) / d;
  let e = (1.0 - min(a, vec2f(1.0))) * (1.0 - smoothstep(vec2f(0.25), vec2f(0.7), d));
  return max(e.x, e.y);
}
@fragment fn grid_fs(p: Floor) -> @location(0) vec4f {
  let q = p.at.xz; let f = 1.0 - smoothstep(v.reach * 0.25, v.reach, length(q - v.middle));
  return vec4f(v.ink, (rule(q, v.step) * v.grid + rule(q, v.step * 5.0) * v.grid * 1.2) * f);
}

// ---- mesh lines, and one mip from the next
@fragment fn fill_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  let n = normalize(b.normal);
  return vec4f(fogged(shown(neutral(dull_light(n, Lit(sunlit(b.lit, b.px.xy), 1.0)) * skin.line.rgb * v.exposure)), b.at), 1.0);
}
@fragment fn line_fs(b: Bit) -> @location(0) vec4f { return vec4f(fogged(vec3f(0.0627, 0.0627, 0.0784), b.at), 0.55); }
// ---- what is picked: an outline over the finished picture. Handles: plain colours, in front of everything
@fragment fn over_fs(b: Bit) -> @location(0) vec4f { return vec4f(shown(b.color.rgb), b.color.a); }
@fragment fn mask_fs(b: Bit) -> @location(0) vec4f { return vec4f(b.color.a, 0.0, 0.0, 1.0); }
fn around(at: vec2f, r: f32) -> f32 {
  var m = 0.0;
  for (var i = 0; i < 16; i++) { let a = f32(i) * 0.3926991; m = max(m, textureSampleLevel(above, above_edge, (at + vec2f(cos(a), sin(a)) * r) / vec2f(textureDimensions(above)), 0.0).r); }
  return m;
}
@fragment fn outline_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  let c = textureLoad(above, vec2i(px.xy), 0).r; let a = around(px.xy, 2.0); let b = around(px.xy, 3.6);
  let w = a * (1.0 - c); let k = b * (1.0 - c) * (1.0 - a);
  return vec4f(shown(mix(vec3f(0.063, 0.063, 0.078), vec3f(1.0), w / max(w + k, 0.001))), clamp(w + k, 0.0, 1.0));
}
@group(0) @binding(0) var above: texture_2d<f32>;
@group(0) @binding(1) var above_edge: sampler;
@fragment fn half_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  return textureSampleLevel(above, above_edge, px.xy * 2.0 / vec2f(textureDimensions(above)), 0.0);
}
