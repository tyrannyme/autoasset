// The stage: one soft sun with a wide shadow, a small bright room for the shine, a quiet ground.
// The light model (GGX with energy compensation, prefiltered room, variance shadows, neutral tone
// curve) follows three.js r185, MIT. See THIRD_PARTY.md.
// RAW stands in front of this text. true: a scene is kept as light, and glow, tone curve and colour come after,
// from finish_fs. false: every dot is made into its colour at once.
struct Bulb { place: vec3f, reach: f32, power: vec3f, decay: f32, dir: vec3f, outside: f32, inside: f32, sheet: f32, b: f32, c: f32 } // outside, inside: the cosines of a cone; -1 for light all round. sheet: the first of its shadow maps, -1 for none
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
  top: vec3f, back: f32,          // back: 0 the ground, 1 one colour, 2 a sky from top to low, 3 nothing, 4 a painted sky, 5 a photographed one
  low: vec3f, suns: f32,          // suns: how many of the many lights of a fine picture are the sun, the rest are the sky
  fog: vec3f, thick: f32,         // thick: 0 for none
  sun_tint: vec3f, disc: f32,     // the sun's colour in a painted sky; the cosine of half its width
  clouds: f32, stars: f32, seed: vec2f,
  glow: vec4f,                    // around bright things: strength, from which brightness, how wide; then how dark the corners are
  grade: vec4f,                   // colour, contrast, height of the middle of everything; how far the camera sees, 0 for no end
  pool_at: vec4f, pool_color: vec4f, pool: vec4f, // water: its middle and half its size; its colour and strength, 0 for none; its height, whether it is round; which sample of a picture at rest this is, 0 for none; how many lamps
  lamps: array<Bulb, 12>,
  air: vec4f,                     // a photographed sky: how far it is turned, its strength, how blurred it is behind the work, and which one, 0 for none
  soft_air: array<vec4f, 9>,      // what a dull surface sees of it. The first three w values hold pixel scale, fifth-line gain and axis opacity.
  lens: vec4f,                    // for a finished picture: how wide the lens is, how far away things are sharp, how fast they blur. The last: 1 while drawing what water mirrors
  probe: vec4f,                   // where around_map was seen from; the last: 1 when there is one
}
struct Item { place: mat4x4f, square: mat4x4f, tint: vec4f } // tint.a: opacity of a handle, strength of an outline
struct Skin { base: vec4f, glow: vec3f, rough: f32, metal: f32, cut: f32, bump: f32, two: f32, line: vec4f, hidden: vec4f, through: vec4f, murk: vec4f, mid: vec4f } // mid: the middle of its part. hidden.x: how much of the red of rough_map counts, as light that corners keep out. through: how much light goes through, how much it bends, whether the dots of a picture stay sharp, whether it is thick. murk: the colour light has after w metres inside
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
@group(2) @binding(6) var clear_map: texture_2d<f32>;
@group(1) @binding(6) var lamp_maps: texture_depth_2d_array;
@group(1) @binding(7) var sky_maps: texture_depth_2d_array;
@group(0) @binding(13) var photo_map: texture_2d<f32>;
@group(0) @binding(14) var shine_map: texture_2d<f32>;
@group(0) @binding(15) var photo_edge: sampler;
@group(0) @binding(16) var around_map: texture_cube<f32>;
@group(0) @binding(17) var fill_map: texture_2d<f32>;
const PI = 3.141592653589793;
// ---- a photographed sky
fn photo_uv(d: vec3f) -> vec2f { return vec2f(fract(atan2(d.z, d.x) / (2.0 * PI) + 0.5 + v.air.x), acos(clamp(d.y, -1.0, 1.0)) / PI); }
fn photo(d: vec3f) -> vec3f { return textureSampleLevel(photo_map, photo_edge, photo_uv(d), 0.0).rgb * v.air.y; }
fn photo_shine(d: vec3f, rough: f32) -> vec3f { return textureSampleLevel(shine_map, photo_edge, photo_uv(d), rough * 5.0).rgb * v.air.y; }
fn photo_dull(n: vec3f) -> vec3f {
  let a = v.air.x * 2.0 * PI; let d = vec3f(n.x * cos(a) - n.z * sin(a), n.y, n.x * sin(a) + n.z * cos(a)); let s = v.soft_air;
  return max(s[0].rgb + s[1].rgb * d.y + s[2].rgb * d.z + s[3].rgb * d.x + s[4].rgb * d.x * d.y + s[5].rgb * d.y * d.z + s[6].rgb * (3.0 * d.z * d.z - 1.0) + s[7].rgb * d.x * d.z + s[8].rgb * (d.x * d.x - d.y * d.y), vec3f(0.0)) * v.air.y;
}

// ---- what metal mirrors: everything as seen from one place, left and right exchanged. A line down is followed to the ground, any other to the edge of the scene
fn around_here(p: vec3f, r: vec3f, rough: f32) -> vec3f {
  let far = select(v.radius, clamp((v.ground - p.y) / min(r.y, -1e-4), 0.0, v.radius), r.y < 0.0); let d = p + r * far - v.probe.xyz;
  return textureSampleLevel(around_map, photo_edge, vec3f(-d.x, d.y, d.z), rough * 6.0).rgb;
}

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
// A picture made of few dots can keep them sharp: they blend only where two of them meet within one dot of the screen.
@vertex fn tint_vs(c: Corner, @builtin(instance_index) i: u32) -> Bit { var o = placed(c, i); o.lit = (items[i].place * vec4f(skin.mid.xyz, 1.0)).xyz; return o; }
fn dabbed(m: texture_2d<f32>, uv: vec2f) -> vec4f {
  if (skin.through.z <= 0.0) { return textureSample(m, paint, uv); }
  let size = vec2f(textureDimensions(m)); let p = uv * size; let seam = floor(p + 0.5); let w = clamp(fwidth(p), vec2f(0.00001), vec2f(1.0));
  return textureSampleGrad(m, paint, (seam + clamp((p - seam) / w, vec2f(-0.5), vec2f(0.5))) / size, dpdx(uv), dpdy(uv));
}
@fragment fn cut_fs(b: Bit) { if (dabbed(base_map, b.uv).a * skin.base.a * b.color.a < skin.cut) { discard; } }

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
fn woven(p: vec2f) -> f32 { return fract(52.9829189 * fract(dot(p, vec2f(0.06711056, 0.00583715)))); }
fn noise(p: vec2f) -> f32 { return woven(p + 5.588238 * v.pool.z); }
// A picture at rest adds up suns that stand side by side on the disc. So that nobody sees them one by one, each dot looks a
// little beside the sun of this turn, less than the gap to the next. How far that is on the map grows with the way to what is in
// between, so every stretch of the way is looked at in its own spot, each twice as long as the last.
const ASIDE = 0.3; // of half the disc: SUNS_WIDE in stage.blood leaves room for it
fn rested(at: vec2f, z: f32, px: vec2f) -> f32 {
  let one = 1.0 / f32(textureDimensions(hard_map).x); let wide = 2.75 * ASIDE * sqrt(max(0.0, 1.0 - v.disc * v.disc)) / v.disc; // 2.75: how deep the sun's map is, by half its width, over two
  let own = vec2f(woven(px), woven(px.yx + 47.3)); var lit = 0.0;
  for (var i = 0; i < 2; i++) {
    let c = fract(own + (v.pool.z * 2.0 + f32(i)) * vec2f(0.7548777, 0.5698403)); let a = c.x * 2.0 * PI; let way = vec2f(cos(a), sin(a)) * sqrt(c.y); var low = 0.0; var high = 1.5 * one / max(wide, 0.0001); var hidden = 0.0;
    for (var k = 0; k < 9 && low < z; k++) {
      let o = at + way * (one + wide * (low + high) * 0.5 * f32(k > 0));
      hidden += max(0.0, select(1.0, textureSampleCompareLevel(hard_map, compare, o, z - high), high < z) - textureSampleCompareLevel(hard_map, compare, o, z - low)); low = high; high *= 2.0;
    }
    lit += 0.5 * (1.0 - min(hidden, 1.0));
  }
  return lit;
}
fn sunlit(at: vec3f, px: vec2f) -> f32 {
  let z = at.z - v.slack;
  if (any(at.xy < vec2f(0.0)) || any(at.xy > vec2f(1.0)) || z > 1.0) { return 1.0; }
  if (v.crisp > 0.0) {
    if (v.pool.z > 0.0) { return rested(at.xy, z, px); }
    let r = v.crisp / f32(textureDimensions(hard_map).x); let turn = noise(vec2f(px.x, v.size.y - px.y)) * 2.0 * PI;
    var s = 0.0;
    for (var i = 0; i < 8; i++) {
      let a = f32(i) * 2.399963229728653 + turn; let o = vec2f(cos(a), -sin(a)) * sqrt((f32(i) + 0.5) / 8.0) * r;
      s += textureSampleCompareLevel(hard_map, compare, at.xy + o, z);
    }
    return s / 8.0;
  }
  let d = textureSampleLevel(soft_map, smooth_edge, at.xy, 0.0).rg;
  if (z <= d.x) { return 1.0; }
  let spread = max(d.y * d.y, 0.0000001); let off = z - d.x;
  return clamp((spread / (spread + off * off) - 0.3) / 0.65, 0.0, 1.0);
}

// ---- lamps
fn lamp_at(i: u32, p: vec3f) -> vec4f { // the way to a lamp, and what is left of its light
  let l = v.lamps[i]; let w = l.place - p; let d = max(length(w), 0.0001); let dir = w / d; let fade = saturate(1.0 - pow(d / l.reach, 4.0));
  let cone = select(1.0, smoothstep(l.outside, max(l.inside, l.outside + 0.00001), -dot(dir, l.dir)), l.outside > -1.0);
  return vec4f(dir, fade * fade * cone / max(pow(d, l.decay), 0.00001));
}
// A lamp with a cone has one shadow map, a lamp that shines all round has six, one for each side of a box. See aims in stage.c.
fn lamp_seen(i: u32, p: vec3f, n: vec3f, px: vec2f) -> f32 {
  let l = v.lamps[i]; if (l.sheet < 0.0) { return 1.0; }
  let size = f32(textureDimensions(lamp_maps).x); var w = p - l.place; let a = abs(w); var layer = i32(l.sheet); var f = l.dir; var k = 0.98;
  if (l.outside > -1.0) { let c = max(l.outside, 0.17); k = 0.97 * c / sqrt(max(1.0 - c * c, 0.0001)); }
  else if (a.x >= a.y && a.x >= a.z) { f = vec3f(sign(w.x), 0.0, 0.0); layer += select(1, 0, w.x > 0.0); }
  else if (a.y >= a.z) { f = vec3f(0.0, sign(w.y), 0.0); layer += select(3, 2, w.y > 0.0); }
  else { f = vec3f(0.0, 0.0, sign(w.z)); layer += select(5, 4, w.z > 0.0); }
  let s = normalize(cross(f, select(vec3f(0.0, 1.0, 0.0), vec3f(0.0, 0.0, 1.0), abs(f.y) > 0.9))); let u = cross(s, f);
  w += n * (0.008 + 4.0 * max(dot(w, f), 0.0) / (k * size)); let d = dot(w, f); if (d <= 0.05) { return 1.0; }
  let at = vec2f(dot(w, s), -dot(w, u)) * k / d * 0.5 + 0.5; let z = l.reach / (l.reach - 0.05) * (1.0 - 0.05 / d) - 0.00002; let turn = noise(px) * 2.0 * PI; var sum = 0.0;
  if (v.back == 6.0) { return textureSampleCompareLevel(lamp_maps, compare, at, layer, z); } // what metal mirrors is small
  for (var j = 0; j < 5; j++) { let q = f32(j) * 2.3999632 + turn; sum += textureSampleCompareLevel(lamp_maps, compare, at + vec2f(cos(q), sin(q)) * sqrt((f32(j) + 0.5) / 5.0) * 1.6 / size, layer, z); }
  return sum / 5.0;
}

// ---- how open a place is: one shadow map for each of a few ways to the sky. See skies in stage.c
struct Lit { sun: f32, sky: f32, open: f32, shine: f32 } // how much of the sun and of the sky reaches a point; how much of the light from everywhere does, and of what it mirrors
fn openness(p: vec3f, n0: vec3f, away: vec3f, px: vec2f) -> vec3f {
  let ways = i32(textureNumLayers(sky_maps)); if (ways < 2 || v.crisp <= 0.0) { return vec3f(1.0); }
  let size = f32(textureDimensions(sky_maps).x); let mine = vec2i(px) & vec2i(1); // where in its block of four dots
  let turn = noise(floor(px * 0.5)) * PI; let c = cos(turn); let e = sin(turn); // a picture at rest turns all ways a little further each time. Turning the place back instead keeps them numbers known beforehand
  let b = v.pool.z * 1.9416; let back = mat3x3f(vec3f(cos(b), 0.0, -sin(b)), vec3f(0.0, 1.0, 0.0), vec3f(sin(b), 0.0, cos(b))); let n = back * n0; let r = back * reflect(-away, n0);
  let q = back * ((p + n0 * (0.01 + 5.0 * v.radius / size) - vec3f(v.middle.x, v.grade.z, v.middle.y)) / v.radius); var sky = vec4f(0.0, 0.0001, 0.0, 0.0001); var open = 0.0;
  for (var i = 0; i < ways; i++) {
    let y = (f32(i) + 0.5) / f32(ways); let a = f32(i) * 2.3999632; let f = vec3f(cos(a) * sqrt(1.0 - y * y), y, sin(a) * sqrt(1.0 - y * y));
    let s = normalize(vec3f(-f.z, 0.0, f.x)); let u = cross(s, f); let w = dot(n, f); let near = dot(f, q);
    let lean = select(vec2f(0.0), vec2f(dot(s, n), dot(u, n)) / max(w, 0.05), w > 0.0); // so that a slanted surface doesn't shade itself
    let j = (mine.x + 2 * mine.y + i) & 3; let g = (0.35 + 0.65 * f32(j) / 3.0) * 0.025; let o = select(select(vec2f(-c, -e), vec2f(e, -c), j == 1), select(vec2f(-e, c), vec2f(c, e), j == 3), j > 1) * g;
    let k = vec2f(dot(s, q), dot(u, q)) + o; let z = 0.5 - 0.5 * (near - clamp(dot(o, lean), -0.2, 0.2));
    var free = 1.0; if (all(abs(k) < vec2f(1.0))) { free = textureSampleCompareLevel(sky_maps, compare, vec2f(k.x, -k.y) * 0.5 + 0.5, i, z); }
    let l = pow(max(dot(r, f), 0.0), 6.0); sky += vec4f(max(w, 0.0) * free, max(w, 0.0), l * free, l); open += free / f32(ways);
  }
  // the four dots of a block each took other samples: they share them
  let to = 0.5 - vec2f(mine); sky += dpdxFine(sky) * to.x; sky += dpdyFine(sky) * to.y; open += dpdxFine(open) * to.x; open += dpdyFine(open) * to.y;
  let much = smoothstep(0.12, 0.4, open); let shut = smoothstep(0.05, 0.3, open); // a little light at the seams of a closed room is none
  return vec3f(sky.x / sky.y * shut, much, mix(much, sky.z / sky.w * shut, saturate(sky.w * 2.0)));
}
fn lit_here(b: Bit) -> Lit {
  let n = normalize(b.normal); let away = normalize(select(v.eye - b.at, -v.forward, v.flat_view > 0.0)); let o = openness(b.at, select(-n, n, dot(n, away) > 0.0), away, b.px.xy); return Lit(sunlit(b.lit, b.px.xy), o.x, o.y, o.z);
}

// ---- a fine picture: the sun as many small suns over its disc, the sky as lights from all over it, each with its own shadow.
// Each has two maps: a sharp one of what the camera looks at, and a coarse one of everything.
struct Lamp { near: mat4x4f, wide: mat4x4f, dir: vec3f, near_step: f32, middle: vec3f, wide_step: f32, reach: f32, a: f32, b: f32, c: f32 }
@group(1) @binding(3) var big: texture_depth_2d_array;
@group(1) @binding(4) var small: texture_depth_2d_array;
@group(1) @binding(5) var<storage, read> lamps: array<Lamp>;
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
  return Lit(sun / v.suns, sky / whole, 1.0, 1.0);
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
fn linear(c: vec3f) -> vec3f { return select(pow((c + 0.055) / 1.055, vec3f(2.4)), c / 12.92, c <= vec3f(0.04045)); }
fn unseen(c0: vec3f) -> vec3f { // the light that shown(neutral()) makes into this colour, itself in linear light
  let c = min(c0, vec3f(0.995)); let next = max(c.r, max(c.g, c.b)); var k = c;
  if (next >= 0.76) { let peak = 0.0576 / (1.0 - next) + 0.52; let g = 1.0 / (0.15 * (peak - next) + 1.0); k = max((c - next * (1.0 - g)) * peak / (next * g), vec3f(0.0)); }
  let x = min(k.r, min(k.g, k.b)); return (k + select(0.04, sqrt(x / 6.25) - x, x < 0.04)) / v.exposure;
}
fn seen_light(c: vec3f) -> vec3f { if (RAW) { return c; } return shown(neutral(c * v.exposure)); }
fn seen_color(c: vec3f) -> vec3f { if (RAW) { return unseen(linear(c)); } return c; }
// Things fade into the fog with the square of how deep they are in the picture. It lies over the finished colour, as in the picked window.
fn depth(p: vec3f) -> f32 { let d = dot(p - v.eye, v.forward) * v.thick; return exp(-d * d); }
fn fogged(c: vec3f, at: vec3f) -> vec3f { return mix(select(shown(v.fog), v.fog, RAW), c, depth(at)); }
// What keeps the sky out sends some of its light on, more the paler it is. o: how much of the sky is seen. After Jimenez and others, 2016, and less of it where most of the sky is seen: what stands there may be dark
fn lifted(o: f32, base: vec3f) -> vec3f {
  if (v.crisp <= 0.0) { return vec3f(1.0); } let c = saturate(base); return 1.0 + (1.0 - o) * max(vec3f(0.0), ((2.0404 * c - 0.3324) * o - 4.7951 * c + 0.6417) * o + 2.7552 * c - 0.3097);
}
fn dull_light(n: vec3f, lit: Lit) -> vec3f {
  if (v.air.w > 0.0) { return photo_dull(n) * mix(lit.open, lit.sky, 0.5 * n.y + 0.5) + saturate(dot(n, v.to_sun)) * v.sunlight * lit.sun / PI; }
  return (mix(v.earth * lit.open, v.sky * lit.sky, 0.5 * n.y + 0.5) + saturate(dot(n, v.to_sun)) * v.sunlight * lit.sun) / PI + room_light(n, 1.0) * mix(lit.open, lit.sky, 0.5 * n.y + 0.5);
}
// Light of the lamps that comes by way of walls and ground. fill_map knows how pale and how far away these are, seen from a lamp:
// light goes round in a room until it is swallowed, so all of it gets about the same. Without that it is a guess, more where less of the sky is seen.
fn lamps_around(p: vec3f, n: vec3f, open: f32, px: vec2f) -> vec3f {
  var c = vec3f(0.0);
  for (var i = 0u; i < u32(v.pool.w); i++) {
    let l = v.lamps[i]; let d = distance(l.place, p); let fade = saturate(1.0 - pow(d / l.reach, 4.0)); let part = select(1.0, 0.5 - 0.5 * l.outside, l.outside > -1.0);
    if (l.b > 0.0) { let k = textureLoad(fill_map, vec2i(i32(l.b) - 1, 0), 0); let far = d * d / max(k.a * 4.0, 1e-4);
      var in_reach = 1.0; if (open > 0.0 && d * d > k.a && far < 3.0) { in_reach = mix(1.0 - smoothstep(0.0, 0.3, open), 1.0, lamp_seen(i, p, n, px)); } // out in the open, farther than what the lamp sees and hidden from it: that may be the inside of a thing
      c += l.power * k.rgb * part / (1.0 + far * far) * in_reach; }
    else { c += l.power * fade * fade * part / (d * d + 4.0) * mix(0.42, 0.06, open); }
  }
  return c;
}
// v.probe holds the lamp's reach and power here. What a lamp sees around it: how much light a thing sends on, as far as the lamp reaches, and how large the piece is that a dot stands for
@fragment fn pale_fs(b: Bit) -> @location(0) vec4f {
  let base = dabbed(base_map, b.uv) * skin.base * b.color; if (base.a < skin.cut) { discard; }
  let way = b.at - v.eye; let d2 = dot(way, way); let fade = saturate(1.0 - d2 * d2 / pow(v.probe.x, 4.0));
  let slant = max(abs(dot(normalize(b.normal), way)) / sqrt(max(d2, 1e-8)), 0.02); let bright = dot(v.probe.yzw, saturate(base.rgb)) * slant / (PI * max(d2, 1e-8));
  return vec4f(saturate(base.rgb) * fade * fade * 0.96 * min(1.0, 4.5 / max(bright, 1e-4)), min(d2 / slant, 2000.0)); // a shade that nearly touches its lamp lights no room: a finished picture leaves such bright dots out too (no_more)
}
fn dull_lamps(p: vec3f, n: vec3f, px: vec2f) -> vec3f {
  var c = vec3f(0.0);
  for (var i = 0u; i < u32(v.pool.w); i++) { let a = lamp_at(i, p); let k = a.w * saturate(dot(n, a.xyz)); if (k > 0.0) { c += v.lamps[i].power * k * lamp_seen(i, p, n, px) / PI; } }
  return c;
}
// No sky maps or local lamps in the soft-shadow studio. Share the material calculation.
@fragment fn studio_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  return body(b, front, Lit(sunlit(b.lit, b.px.xy), 1.0, 1.0, 1.0), false, true);
}
@fragment fn body_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f { return body(b, front, lit_here(b), false, false); }
// Glass is drawn twice more: what is behind it takes its colour, then its own shine and glow are added.
@fragment fn glass_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f { return body(b, front, lit_here(b), true, false); }
@fragment fn glass_fine_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f { return body(b, front, Lit(1.0, 1.0, 1.0, 1.0), true, false); }
@fragment fn tint_fs(b: Bit) -> @location(0) vec4f {
  let base = dabbed(base_map, b.uv) * skin.base * b.color; let t = glassy(b.uv); if (t <= 0.02 || base.a < skin.cut || under_water(b.at)) { discard; }
  let f0 = pow((skin.through.y - 1.0) / (skin.through.y + 1.0), 2.0); let k = 1.0 - saturate(abs(dot(normalize(b.normal), normalize(select(v.eye - b.at, -v.forward, v.flat_view > 0.0)))));
  var c = base.rgb * t * (1.0 - f0 - (1.0 - f0) * pow(k, 5.0));
  if (skin.through.w > 0.0 && skin.murk.w > 0.0) { // each side takes what lies between it and the middle
    let away = normalize(select(v.eye - b.at, -v.forward, v.flat_view > 0.0)); let deep = max(dot(b.at - b.lit, away) * sign(dot(b.normal, away)), 0.0); c *= pow(skin.murk.rgb, vec3f(deep / skin.murk.w));
  }
  if (RAW) { return vec4f(c, 1.0); } return vec4f(pow(saturate(c), vec3f(1.0 / 2.2)), 1.0);
}
fn glassy(uv: vec2f) -> f32 { return skin.through.x * dabbed(clear_map, uv).r * (1.0 - max(skin.metal, 0.0) * dabbed(rough_map, uv).b); }
fn under_water(p: vec3f) -> bool { return v.lens.w > 0.0 && p.y < v.pool.x; }
@fragment fn body_fine_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  return body(b, front, many(b.at, normalize(b.normal) * select(1.0, -1.0, !front && skin.two > 0.0)), false, false);
}
// How much of one light a surface sends to the eye.
struct Skinned { n: vec3f, away: vec3f, facing: f32, rough: f32, dull: vec3f, f0: vec3f, fab: vec2f }
fn sent_on(s: Skinned, l: vec3f) -> vec3f {
  let nl = saturate(dot(s.n, l)); let h = normalize(l + s.away); let nh = saturate(dot(s.n, h)); let vh = saturate(dot(s.away, h));
  let a = s.rough * s.rough; let a2 = a * a; let kick = exp2((-5.55473 * vh - 6.98316) * vh);
  let vis = 0.5 / max(nl * sqrt(a2 + (1.0 - a2) * s.facing * s.facing) + s.facing * sqrt(a2 + (1.0 - a2) * nl * nl), 1e-6);
  let den = nh * nh * (a2 - 1.0) + 1.0; let fal = split(s.rough, nl); let lost = (1.0 - s.fab.x - s.fab.y) * (1.0 - fal.x - fal.y); let mean = s.f0 + (1.0 - s.f0) * 0.047619;
  let shine = (s.f0 * (1.0 - kick) + kick) * vis * a2 / (PI * den * den) + (s.f0 * s.fab.x + s.fab.y) * (s.f0 * fal.x + fal.y) * mean / (1.0 - lost * mean + 1e-6) * lost;
  return nl * (shine + s.dull / PI);
}
fn body(b: Bit, front: bool, lit: Lit, glass: bool, studio: bool) -> vec4f {
  let base = dabbed(base_map, b.uv) * skin.base * b.color;
  let orm = dabbed(rough_map, b.uv);
  let glow = dabbed(glow_map, b.uv).rgb * skin.glow; let clear = skin.through.x * dabbed(clear_map, b.uv).r * (1.0 - max(skin.metal, 0.0) * orm.b);
  let bent = dabbed(bump_map, b.uv).xyz * 2.0 - 1.0;
  let dx = dpdx(b.at); let dy = -dpdy(b.at); let ux = dpdx(b.uv); let uy = -dpdy(b.uv);
  if (base.a < skin.cut || under_water(b.at) || (skin.through.x > 0.0 && (clear > 0.02) != glass)) { discard; }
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
  let seen_sky = mix(lit.open, lit.sky, 0.5 * n.y + 0.5); let lift = lifted(seen_sky, base.rgb);
  if (skin.metal < 0.0) { return vec4f(fogged(seen_light((dull_light(n, lit) + (dull_light(n, Lit(0.0, lit.sky, lit.open, 0.0))) * (lift - 1.0) + dull_lamps(b.at, flat_n, b.px.xy) + lamps_around(b.at, flat_n, lit.open, b.px.xy)) * base.rgb + glow), b.at), 1.0); }
  let metal = skin.metal * orm.b;
  let rough = min(max(skin.rough * orm.g, 0.0525) + max(max(edge.x, edge.y), edge.z), 1.0);
  let away = normalize(select(v.eye - b.at, -v.forward, v.flat_view > 0.0)); let facing = saturate(dot(n, away));
  let dull = base.rgb * (1.0 - metal) * select(1.0, 1.0 - clear, glass); let f0 = mix(vec3f(0.04), base.rgb, metal);
  let fab = split(rough, facing);
  // sun and lamps
  let s = Skinned(n, away, facing, rough, dull, f0, fab); var c = v.sunlight * lit.sun * sent_on(s, v.to_sun);
  if (!studio) { for (var i = 0u; i < u32(v.pool.w); i++) { let a = lamp_at(i, b.at); if (a.w > 0.0 && dot(n, a.xyz) > 0.0) { c += v.lamps[i].power * a.w * lamp_seen(i, b.at, flat_n, b.px.xy) * sent_on(s, a.xyz); } } }
  // sky and earth, then the room. Corners keep out both, but not the sun
  let open = ((orm.r - 1.0) * skin.hidden.x + 1.0) * seen_sky;
  let kept = select(open, (orm.r - 1.0) * skin.hidden.x + 1.0, v.crisp > 0.0 && v.suns > 0.0 && lit.shine < 1.0);
  let open_shine = saturate(pow(facing + kept, exp2(-16.0 * rough - 1.0)) - 1.0 + kept) * lit.shine;
  let photographed = v.air.w > 0.0; if (!photographed) { c += mix(v.earth * lit.open, v.sky * lit.sky, 0.5 * n.y + 0.5) * lift * dull / PI * ((orm.r - 1.0) * skin.hidden.x + 1.0); }
  let r = normalize(mix(reflect(-away, n), n, rough * rough * rough * rough));
  var near: vec3f; var around: vec3f;
  if (photographed) { near = photo_shine(r, rough); around = photo_dull(n); } else { near = vec3f(room_light(r, rough)); around = vec3f(room_light(n, 1.0)); }
  let plain = bounce(vec3f(0.04), fab); let metallic = bounce(base.rgb, fab); let once = mix(plain.once, metallic.once, metal); let more = mix(plain.more, metallic.more, metal);
  let mirrors = !studio && v.probe.w > 0.0 && metal > 0.5;
  if (mirrors) { c += (around_here(b.at, r, rough) * once + around_here(b.at, n, 1.0) * more) * ((orm.r - 1.0) * skin.hidden.x + 1.0); }
  else {
    c += (near * once + around * more) * open_shine;
    if (v.crisp > 0.0 && !photographed) { // a scene mirrors the light it stands in
      c += (mix(v.earth, v.sky, saturate(0.5 + 0.75 * r.y)) * once + mix(v.earth, v.sky, saturate(0.5 + 0.75 * n.y)) * more) / PI * open_shine;
    }
  }
  if (!studio && v.pool.w > 0.0) { let k = lamps_around(b.at, flat_n, lit.open, b.px.xy); c += k * dull * (1.0 - plain.once - plain.more); if (!mirrors) { c += k * (once + more); } }
  c += dull * (1.0 - plain.once - plain.more) * around * open * lift + glow;
  if (glass) { let d = dot(b.at - v.eye, v.forward) * v.thick; let k = seen_light(c) * exp(-d * d); return vec4f(k, saturate(max(k.r, max(k.g, k.b)))); }
  return vec4f(fogged(seen_light(c), b.at), select(1.0, base.a, skin.cut < 0.0));
}

@fragment fn first_fs() {}

// ---- effects: triangles that shine by themselves
struct Spark { @builtin(position) px: vec4f, @location(0) at: vec3f, @location(1) color: vec4f, @location(2) uv: vec2f }
@group(1) @binding(0) var spark_map: texture_2d<f32>;
@group(1) @binding(1) var spark_edge: sampler;
@vertex fn spark_vs(@location(0) at: vec3f, @location(1) color: vec4f, @location(2) uv: vec2f) -> Spark { return Spark(v.look * vec4f(at, 1.0), at, color, uv); }
@vertex fn spark_round_vs(@location(0) at: vec3f, @location(1) color: vec4f, @location(2) uv: vec2f) -> Spark { return Spark(v.look * vec4f(at, 1.0), at, color, uv * 2.0 - 1.0); }
fn spark_over(s: Spark, c0: vec4f) -> vec4f { let c = max(s.color * c0, vec4f(0.0)); return vec4f(fogged(seen_light(c.rgb), s.at), min(c.a, 1.0)); }
fn spark_add(s: Spark, c0: vec4f) -> vec4f { // where the picture has no background, light needs something to be seen on
  let c = max(s.color * c0, vec4f(0.0)); let a = min(c.a, 1.0); return vec4f(seen_light(c.rgb) * a * depth(s.at), select(0.0, a, v.back == 3.0));
}
@fragment fn spark_over_fs(s: Spark) -> @location(0) vec4f { return spark_over(s, textureSample(spark_map, spark_edge, s.uv)); }
@fragment fn spark_add_fs(s: Spark) -> @location(0) vec4f { return spark_add(s, textureSample(spark_map, spark_edge, s.uv)); }
fn from_middle(s: Spark) -> vec4f { return textureSample(spark_map, spark_edge, s.uv * 0.5 + 0.5) * vec4f(1.0, 1.0, 1.0, 1.0 - smoothstep(0.0, 1.0, length(s.uv))); }
@fragment fn round_over_fs(s: Spark) -> @location(0) vec4f { return spark_over(s, from_middle(s)); }
@fragment fn round_add_fs(s: Spark) -> @location(0) vec4f { return spark_add(s, from_middle(s)); }

// ---- water: its own colour, and what it mirrors, more of it the flatter one looks. The mirrored picture comes with left and right exchanged
fn ripples(k: vec2f) -> vec2f { return vec2f(cos(dot(k, vec2f(3.1, 1.7))) * 0.042 + cos(dot(k, vec2f(7.3, -3.1))) * 0.018, cos(dot(k, vec2f(1.7, 4.1))) * 0.036 + cos(dot(k, vec2f(-4.1, 8.3))) * 0.016); }
fn water_color(n: vec3f) -> vec3f {
  return v.pool_color.rgb * (v.sky * 0.35 + v.sunlight * 0.25) * (max(dot(n, v.to_sun), 0.0) * 0.35 + 0.65);
}
fn water_glint(n: vec3f, d: vec3f) -> vec3f { // d: the way the eye looks
  return v.sunlight * 0.5 * pow(max(dot(n, normalize(v.to_sun - d)), 0.0), 220.0) * 0.75; }
@vertex fn pool_vs(@builtin(vertex_index) i: u32) -> Floor {
  let c = array(vec2f(-1.0, -1.0), vec2f(1.0, -1.0), vec2f(-1.0, 1.0), vec2f(1.0, -1.0), vec2f(1.0, 1.0), vec2f(-1.0, 1.0))[i % 6u]; let q = v.pool_at.xy + c * v.pool_at.zw;
  let p = vec3f(q.x, v.pool.x, q.y); return Floor(v.look * vec4f(p, 1.0), p, vec3f(c, 0.0));
}
@fragment fn pool_fs(p: Floor) -> @location(0) vec4f {
  let far = length(p.lit.xy); let edge = select(1.0, saturate((1.0 - far) / max(fwidth(far), 0.00001) + 0.5), v.pool.y > 0.0);
  let slope = ripples(p.at.xz); let n = normalize(vec3f(-slope.x, 1.0, -slope.y)); let d = normalize(select(p.at - v.eye, v.forward, v.flat_view > 0.0));
  let mirror = select(0.0, pow(1.0 - saturate(dot(-d, n)), 5.0) * 0.965 + 0.035, v.eye.y > v.pool.x);
  let uv = clamp(vec2f(1.0 - p.px.x / v.size.x, p.px.y / v.size.y) + slope * 0.012, vec2f(0.001), vec2f(0.999));
  let k = textureSampleLevel(soft_map, smooth_edge, uv, 0.0).rgb; var c: vec3f;
  if (RAW) { c = mix(water_color(n), k, mirror) + water_glint(n, d); } else { c = shown(mix(neutral((water_color(n) + water_glint(n, d)) * v.exposure), linear(k), mirror)); }
  return vec4f(fogged(c, p.at), mix(v.pool_color.a, 1.0, mirror) * edge);
}

// ---- a painted sky: a sun's glow, stars and three layers of cloud. Nothing moves and nothing is by chance.
fn bits(p: vec3f) -> f32 {
  let n = vec3u(vec3i(floor(p))) * vec3u(73856093u, 19349663u, 83492791u); let k = n.x ^ n.y ^ n.z;
  let a = (k ^ (k >> 15u)) * 0x2c1b3c6du; let b = (a ^ (a >> 12u)) * 0x297a2d39u; return f32((b ^ (b >> 15u)) >> 8u) / 16777216.0;
}
fn puff(p: vec2f) -> f32 {
  let f = fract(p); let u = f * f * (3.0 - 2.0 * f); let q = vec3f(floor(p), 0.0);
  return mix(mix(bits(q), bits(q + vec3f(1.0, 0.0, 0.0)), u.x), mix(bits(q + vec3f(0.0, 1.0, 0.0)), bits(q + vec3f(1.0, 1.0, 0.0)), u.x), u.y);
}
fn puffs(p0: vec2f, n: i32) -> f32 {
  var p = p0; var s = 0.0; var w = 0.5;
  for (var i = 0; i < n; i++) { s += w * puff(p); p = mat2x2f(1.6, 1.2, -1.2, 1.6) * p; w *= 0.5; }
  return s / (1.0 - 2.0 * w);
}
fn cloud(p: vec2f, from_: f32, edge: f32, sun: vec2f, n: i32) -> vec2f { // how much there is, and how much of it faces the sun
  let d = puffs(p, n); let rim = (d - puffs(p + sun * 0.22, n)) * 9.0; return vec2f(smoothstep(from_, from_ + edge, d), smoothstep(0.3, 0.7, rim - (d - from_) * 2.5 + 0.62));
}
fn painted_sky(ray: vec3f) -> vec3f {
  let much = saturate(4.0 * (v.clouds + v.stars)); let facing = max(dot(ray, v.to_sun), 0.0); let low = 1.0 - smoothstep(0.15, 0.85, v.to_sun.y);
  var c = mix(v.low, v.top, smoothstep(-0.15, mix(0.75, 0.28, much), ray.y));
  c += much * v.sun_tint * (pow(facing, 6.0) * (0.35 * low + 0.12) + pow(facing, 64.0) * 0.35);
  c = mix(c, c * 0.6 + v.sun_tint * 0.5, much * low * (1.0 - smoothstep(0.0, 0.45, abs(ray.y))) * pow(facing, 3.0) * 0.6);
  if (v.stars > 0.0 && ray.y > 0.0) {
    let q = ray * 170.0; let cell = floor(q); let o = vec3f(bits(cell + 1.0), bits(cell + 2.0), bits(cell + 4.0)) - 0.5;
    let star = step(0.9, bits(cell)) * (1.0 - smoothstep(0.0, 0.2, length(fract(q) - 0.5 - o * 0.6))); let band = dot(ray, normalize(vec3f(0.55, 0.35, -0.75))) / 0.22;
    let dust = exp(-band * band) * smoothstep(0.35, 0.8, puffs(ray.xz / (ray.y + 0.6) * 2.5 + v.seed * 0.1, 5));
    c += v.stars * smoothstep(0.0, 0.25, ray.y) * (star * (bits(cell + 7.0) * 0.8 + 0.5) + dust * vec3f(0.1, 0.275, 0.325));
  }
  if (v.clouds > 0.0 && ray.y > 0.0) {
    let p = ray.xz / (ray.y + 0.12) + v.seed; let sun = normalize(v.to_sun.xz + 0.0001); let far = 1.0 - smoothstep(0.0, 0.4, ray.y);
    let dark = mix(mix(v.top, v.low, 0.22) * 0.85 + 0.03, v.low, far * 0.5);
    let lit = mix(mix(v.low, v.sun_tint, 0.65) * mix(1.15, 0.55, v.stars) + v.sun_tint * pow(facing, 5.0) * 0.6, v.low, far * 0.35);
    let much_here = smoothstep(0.0, 0.08, ray.y) * saturate(v.clouds * 3.0); let turn = mat2x2f(0.8, -0.6, 0.6, 0.8); let long = vec2f(0.14, 0.9); let b = p * 0.45;
    let specks = cloud(p * 2.6, mix(0.68, 0.5, v.clouds), 0.04, sun, 3); let streaks = cloud(turn * p * long, mix(0.8, 0.56, v.clouds), 0.04, turn * sun * long, 4);
    let broad = cloud(b + (vec2f(puffs(b * 0.7 + 3.1, 3), puffs(b * 0.7 - 5.7, 3)) - 0.5) * 1.6, mix(0.7, 0.4, v.clouds), 0.01, sun * 0.45, 5);
    c = mix(c, mix(dark, lit, specks.y), much_here * specks.x * smoothstep(0.35, 0.55, puffs(p * 0.25 + 9.0, 3)));
    c = mix(c, mix(dark, lit, streaks.y), much_here * streaks.x); c = mix(c, mix(dark, lit, broad.y), much_here * broad.x);
  }
  return c;
}
fn graded(c: vec3f, uv: vec2f) -> vec3f {
  let k = (uv - 0.5) * 1.41421356; let s = (mix(vec3f(dot(c, vec3f(0.2126, 0.7152, 0.0722))), c, v.grade.x) - 0.5) * v.grade.y + 0.5;
  return s * (1.0 - v.glow.w * smoothstep(0.2, 1.0, dot(k, k)));
}
// ---- the ground
struct Page { @builtin(position) px: vec4f, @location(0) ray: vec3f }
@vertex fn back_vs(@builtin(vertex_index) i: u32) -> Page {
  let p = vec2f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0);
  let q = v.unlook * vec4f(p, 1.0, 1.0);
  return Page(vec4f(p, 1.0, 1.0), select(q.xyz / q.w - v.eye, v.forward, v.flat_view > 0.0));
}
@fragment fn sky_fs(p: Page) -> @location(0) vec4f {
  let d = normalize(p.ray); if (v.back == 4.0) { return vec4f(seen_light(painted_sky(d)), 1.0); }
  if (v.back == 6.0) { if (v.air.w > 0.0) { return vec4f(photo(d), 1.0); } return vec4f(mix(v.earth, v.sky, saturate(0.5 + 0.75 * d.y)) / PI, 1.0); } // the light itself, for what metal mirrors
  return vec4f(seen_light(select(photo_shine(d, v.air.z), photo(d), v.air.z <= 0.0)), 1.0);
}
@fragment fn back_fs(p: Page) -> @location(0) vec4f {
  if (v.back == 3.0) { return vec4f(0.0); } // nothing: the picture is cut out
  if (v.back > 0.0) { let c = mix(v.low, v.top, select(1.0, smoothstep(-0.02, 0.55, normalize(p.ray).y), v.back > 1.0)); if (RAW) { return vec4f(c, 1.0); } return vec4f(shown(c), 1.0); }
  let h = v.eye.y - v.ground; var k = 0.0;
  if (h > 0.0 && p.ray.y < 0.0) {
    let q = ((v.eye - p.ray * h / p.ray.y).xz - v.middle) / v.radius - vec2f(0.25, -0.3); let l = dot(q, q);
    k = 0.62 * exp(-l * 0.2) + 0.38 * exp(-l * 0.03);
  }
  let grain = fract(sin(dot(vec2f(p.px.x, v.size.y - p.px.y), vec2f(12.9898, 78.233))) * 43758.5453) - 0.5;
  return vec4f(seen_color(vec3f(mix(v.far, v.near, k) + grain / 255.0)), 1.0);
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
  let a = saturate(1.0 - abs(q) / max(fwidth(q), vec2f(0.000001)));
  let rules = rule(q, v.step) + rule(q, v.step * 5.0) * v.soft_air[1].w;
  return vec4f(shown(v.ink), saturate((rules * v.grid + max(a.x, a.y) * v.soft_air[2].w) * f));
}

// ---- mesh lines, and one mip from the next
@fragment fn lined_fs(b: Bit, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  let n = normalize(b.normal);
  return vec4f(fogged(seen_light((dull_light(n, Lit(sunlit(b.lit, b.px.xy), 1.0, 1.0, 1.0)) + dull_lamps(b.at, n, b.px.xy)) * skin.line.rgb), b.at), 1.0);
}
@fragment fn line_fs(b: Bit) -> @location(0) vec4f { return vec4f(fogged(seen_color(vec3f(0.0627, 0.0627, 0.0784)), b.at), 0.55); }
// ---- what is picked: an outline over the finished picture. Handles: plain colours, in front of everything
@fragment fn over_fs(b: Bit) -> @location(0) vec4f { return vec4f(shown(b.color.rgb), b.color.a); }
@fragment fn mask_fs(b: Bit) -> @location(0) vec4f { return vec4f(b.color.a, 0.0, 0.0, 1.0); }
fn around(at: vec2f, r: f32) -> f32 {
  var m = 0.0;
  for (var i = 0; i < 16; i++) { let a = f32(i) * 0.3926991; m = max(m, textureSampleLevel(above, above_edge, (at + vec2f(cos(a), sin(a)) * r) / vec2f(textureDimensions(above)), 0.0).r); }
  return m;
}
@fragment fn outline_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  let k0 = view_too.soft_air[0].w; let c = textureLoad(above, vec2i(px.xy), 0).r; let a = around(px.xy, 2.0 * k0); let b = around(px.xy, 3.6 * k0);
  let w = a * (1.0 - c); let k = b * (1.0 - c) * (1.0 - a);
  return vec4f(shown(mix(vec3f(0.063, 0.063, 0.078), vec3f(1.0), w / max(w + k, 0.001))), clamp(w + k, 0.0, 1.0));
}
@group(0) @binding(0) var above: texture_2d<f32>;
@group(0) @binding(1) var above_edge: sampler;
@group(1) @binding(0) var<uniform> view_too: View;
@fragment fn half_fs(@builtin(position) px: vec4f) -> @location(0) vec4f {
  return textureSampleLevel(above, above_edge, px.xy * 2.0 / vec2f(textureDimensions(above)), 0.0);
}

// ---- the finish of a scene: a glow around what is bright, the tone curve, then darker corners, colour and contrast, and the handles over it
struct Smear { @builtin(position) px: vec4f, @location(0) uv: vec2f, @location(1) @interpolate(flat) turn: u32 }
@group(1) @binding(0) var from_sheet: texture_2d<f32>;
@group(1) @binding(1) var glow0: texture_2d<f32>;
@group(1) @binding(2) var glow1: texture_2d<f32>;
@group(1) @binding(3) var glow2: texture_2d<f32>;
@group(1) @binding(4) var glow3: texture_2d<f32>;
@group(1) @binding(5) var glow4: texture_2d<f32>;
@group(1) @binding(6) var over_map: texture_2d<f32>;
@vertex fn smear_vs(@builtin(vertex_index) i: u32, @builtin(instance_index) turn: u32) -> Smear {
  let p = vec2f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0); return Smear(vec4f(p, 0.0, 1.0), vec2f(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5), turn);
}
@fragment fn bright_fs(s: Smear) -> @location(0) vec4f {
  let c = textureSampleLevel(from_sheet, smooth_edge, s.uv, 0.0).rgb; return vec4f(c * smoothstep(v.glow.y, v.glow.y + 0.01, dot(c, vec3f(0.2126, 0.7152, 0.0722))), 1.0);
}
@fragment fn lay_fs(s: Smear) -> @location(0) vec4f { return textureLoad(from_sheet, vec2i(s.px.xy), 0); }
@fragment fn smear_fs(s: Smear) -> @location(0) vec4f { // turn: twice the level, one more for up and down
  let one = vec2f(dpdx(s.uv.x), dpdy(s.uv.y)) * select(vec2f(1.0, 0.0), vec2f(0.0, 1.0), (s.turn & 1u) == 1u); let n = 6 + i32(s.turn >> 1u) * 4; let wide = f32(n) / 3.0; let k = 0.39894 / wide;
  var c = textureSampleLevel(from_sheet, smooth_edge, s.uv, 0.0).rgb * k;
  for (var i = 1; i < n; i++) { let w = k * exp(-0.5 * f32(i * i) / (wide * wide)); c += w * (textureSampleLevel(from_sheet, smooth_edge, s.uv + one * f32(i), 0.0).rgb + textureSampleLevel(from_sheet, smooth_edge, s.uv - one * f32(i), 0.0).rgb); }
  return vec4f(c, 1.0);
}
@fragment fn finish_fs(s: Smear) -> @location(0) vec4f {
  var c = textureLoad(from_sheet, vec2i(s.px.xy), 0);
  if (v.glow.x > 0.0) {
    let k = mix(vec2f(1.0, 0.8), vec2f(0.2, 0.4), v.glow.z); let q = mix(vec3f(0.6, 0.4, 0.2), vec3f(0.6, 0.8, 1.0), v.glow.z);
    c += vec4f(v.glow.x * (textureSampleLevel(glow0, smooth_edge, s.uv, 0.0).rgb * k.x + textureSampleLevel(glow1, smooth_edge, s.uv, 0.0).rgb * k.y + textureSampleLevel(glow2, smooth_edge, s.uv, 0.0).rgb * q.x
      + textureSampleLevel(glow3, smooth_edge, s.uv, 0.0).rgb * q.y + textureSampleLevel(glow4, smooth_edge, s.uv, 0.0).rgb * q.z), 0.0);
  }
  let o = textureLoad(over_map, vec2i(s.px.xy), 0); return vec4f(saturate(graded(shown(neutral(c.rgb * v.exposure)), s.uv)) * (1.0 - o.a) + o.rgb, o.a + c.a * (1.0 - o.a));
}
// ---- around_map from what was drawn: first ever smaller copies, then from those one for each roughness. turn: six times the level, and the side of the cube
@group(1) @binding(0) var cube_from: texture_cube<f32>;
fn cube_way(q: Smear) -> vec3f {
  let s = q.uv.x * 2.0 - 1.0; let t = q.uv.y * 2.0 - 1.0;
  return normalize(array(vec3f(1.0, -t, -s), vec3f(-1.0, -t, s), vec3f(s, 1.0, t), vec3f(s, -1.0, -t), vec3f(s, -t, 1.0), vec3f(-s, -t, -1.0))[q.turn % 6u]);
}
struct Three { @location(0) a: vec4f, @location(1) b: vec4f, @location(2) c: vec4f } // three sides at a time
fn side_on(q: Smear, by: u32) -> vec3f { return cube_way(Smear(q.px, q.uv, q.turn + by)); }
fn halved(n: vec3f) -> vec4f { return textureSampleLevel(cube_from, smooth_edge, n, 0.0); }
@fragment fn half_cube_fs(q: Smear) -> Three { return Three(halved(side_on(q, 0u)), halved(side_on(q, 1u)), halved(side_on(q, 2u))); }
@fragment fn cube_fs(q: Smear) -> Three { let l = f32(q.turn / 6u); return Three(softened(side_on(q, 0u), l), softened(side_on(q, 1u), l), softened(side_on(q, 2u), l)); }
fn softened(n: vec3f, level: f32) -> vec4f {
  if (level == 0.0) { return textureSampleLevel(cube_from, photo_edge, n, 0.0); }
  let e = normalize(cross(n, select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(n.y) > 0.9))); let f = cross(n, e); let a = pow(level / 6.0, 4.0); // the square of how wide the light is spread
  var c = vec3f(0.0); var all = 0.0; let dots = f32(textureDimensions(cube_from).x);
  for (var i = 0; i < 32; i++) {
    let u = (f32(i) + 0.5) / 32.0; let up2 = (1.0 - u) / (1.0 + (a - 1.0) * u); let up = sqrt(up2); let side = sqrt(1.0 - up2); let turn = f32(i) * 2.3999632;
    let h = n * up + (e * cos(turn) + f * sin(turn)) * side; let l = 2.0 * up * h - n; let w = dot(n, l); let k = up2 * (a - 1.0) + 1.0;
    let sure = a / (PI * k * k) * 0.25; let small = 0.5 * log2(6.0 * dots * dots / (4.0 * PI * 32.0 * sure)) + 1.0; // a copy whose dots are as wide as one line stands for
    if (w > 0.0) { c += textureSampleLevel(cube_from, photo_edge, l, max(small, 0.0)).rgb * w; all += w; }
  }
  return vec4f(c / all, 1.0);
}
@fragment fn fill_fs(q: Smear) -> @location(0) vec4f { // what lamps_around reads, from what a lamp sees
  var c = vec4f(0.0); var all = 0.0;
  for (var i = 0u; i < 6u; i++) { for (var y = 0; y < 16; y++) { for (var x = 0; x < 16; x++) {
    let p = (vec2f(f32(x), f32(y)) + 0.5) / 16.0; let k = p * 2.0 - 1.0; let w = pow(1.0 + dot(k, k), -1.5); c += w * textureSampleLevel(cube_from, photo_edge, cube_way(Smear(q.px, p, i)), 0.0); all += w;
  } } }
  c /= all; return vec4f(c.rgb / (1.0 - min(c.rgb, vec3f(0.9))) / (PI * max(c.a, 0.05)), c.a);
}
