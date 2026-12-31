// A finished picture: light followed from the eye back to where it comes from, through at most four surfaces.
// Runs after stage.wgsl, in one text. The sampling and the surface follow three-gpu-pathtracer 0.0.27, the glow
// around bright things follows three.js r186, both MIT. See THIRD_PARTY.md.
struct Shot { turn: u32, start: u32, rows: u32, tree: u32, sheet: u32, level: u32, w: u32, h: u32 } // turn: which sample, or how many; level: which half, how many in the first half, or which size of glow; start, rows: the strip of the picture; tree: where the tree over all items starts
struct Paint { base: vec4f, glow: vec3f, rough: f32, metal: f32, cut: f32, bump: f32, two: f32, line: vec4f, hidden: vec4f, through: vec4f, murk: vec4f, maps: vec4u, clear_map: u32, how: u32, x: u32, y: u32 } // how: 1 the dots of its pictures stay sharp, 2 and 4 they end at their edges, across and down
struct Node { lo: vec3f, a: u32, hi: vec3f, b: u32 } // b 0: two children, at a and a+1. b with LEAF: item a. Else b triangles from a
struct Tri { a: vec3f, i: u32, e: vec3f, j: u32, f: vec3f, k: u32 }
@group(0) @binding(5) var<uniform> shot: Shot;
@group(0) @binding(6) var<storage, read> nodes: array<Node>;
@group(0) @binding(7) var<storage, read> tris: array<Tri>;
@group(0) @binding(8) var<storage, read> whose: array<u32>;   // skin, and above it 1 both sides, 2 holes, 4 see-through, 8 throws no shadow
@group(0) @binding(9) var<storage, read> corners: array<f32>;
@group(0) @binding(10) var<storage, read> paints: array<Paint>;
@group(0) @binding(11) var<storage, read> dots: array<u32>;   // four numbers for each picture (start, wide, high, row), then the pictures
@group(0) @binding(16) var bright_map: texture_2d<f32>;        // how much light comes from where in a photographed sky, and its sums
@group(0) @binding(12) var<storage, read_write> sum: array<vec4f>; // two halves of the samples, then the clean picture
const LEAF = 0x80000000u;
const FAR = 1e30;

// ---- chance: scrambled Sobol pairs, so that a few hundred samples already look smooth
var<private> seed: u32;
fn mixed(a: u32) -> u32 { var x = a; x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u; return x; }
fn shuffled(a: u32, s: u32) -> u32 { // Owen's scramble of a number whose bits are the other way round
  var x = a; x += s; x ^= x * 0x6c50b47cu; x ^= x * 0xb82f1e52u; x ^= x * 0xc7afe638u; x ^= x * 0x8d22f6e6u; return x;
}
fn pair(what: u32) -> vec2f {
  let s = mixed(seed ^ (what * 0x9e3779b9u));
  let i = reverseBits(shuffled(reverseBits(shot.turn), s));
  var y = i; y ^= y >> 16u; y ^= (y & 0xff00ff00u) >> 8u; y ^= (y & 0xf0f0f0f0u) >> 4u; y ^= (y & 0xccccccccu) >> 2u; y ^= (y & 0xaaaaaaaau) >> 1u;
  let a = reverseBits(shuffled(i, mixed(s + 1u))); let b = reverseBits(shuffled(y, mixed(s + 2u)));
  return vec2f(vec2u(a, b) >> vec2u(8u)) / 16777216.0;
}

// ---- what a line meets
struct Met { t: f32, u: f32, v: f32, tri: u32, item: u32, side: f32 }
var<private> later: array<u32, 64>;
fn dot_at(m: vec4u, x: i32, y: i32) -> vec4f { return unpack4x8unorm(dots[m.x + u32(y) * m.w + u32(x)]); }
fn paint_at(id: u32, uv0: vec2f, color: bool, how: u32) -> vec4f {
  if (id == 0u) { return vec4f(1.0); }
  let m = vec4u(dots[id * 4u], dots[id * 4u + 1u], dots[id * 4u + 2u], dots[id * 4u + 3u]); let size = vec2i(m.yz);
  let ends = vec2<bool>((how & 2u) != 0u, (how & 4u) != 0u); let uv = select(fract(uv0), saturate(uv0), ends);
  let p = uv * vec2f(size) - 0.5; let f = floor(p); let k = select(p - f, step(vec2f(0.5), p - f), (how & 1u) != 0u); let last = size - 1;
  let a = select((vec2i(f) + size) % size, clamp(vec2i(f), vec2i(0), last), ends); let b = select((a + 1) % size, clamp(vec2i(f) + 1, vec2i(0), last), ends);
  var c = array(dot_at(m, a.x, a.y), dot_at(m, b.x, a.y), dot_at(m, a.x, b.y), dot_at(m, b.x, b.y));
  if (color) { for (var i = 0; i < 4; i++) { let s = c[i].rgb; c[i] = vec4f(select(pow((s + 0.055) / 1.055, vec3f(2.4)), s / 12.92, s <= vec3f(0.04045)), c[i].a); } }
  return mix(mix(c[0], c[1], k.x), mix(c[2], c[3], k.x), k.y);
}
fn corner_uv(i: u32) -> vec2f { return vec2f(corners[i * 12u + 6u], corners[i * 12u + 7u]); }
fn gap(n: Node, o: vec3f, inv: vec3f, best: f32) -> f32 {
  let a = (n.lo - o) * inv; let b = (n.hi - o) * inv; let lo = min(a, b); let hi = max(a, b);
  let near = max(max(lo.x, lo.y), max(lo.z, 0.0)); let far = min(min(hi.x, hi.y), min(hi.z, best));
  return select(FAR, near, near <= far);
}
fn one_over(d: vec3f) -> vec3f { return 1.0 / select(d, vec3f(1e-20), abs(d) < vec3f(1e-20)); }
// shade: whether only something in the way counts. The first thing found will do then, from either side.
fn meet(o0: vec3f, d0: vec3f, limit: f32, shade: bool) -> Met {
  var best = Met(limit, 0.0, 0.0, 0u, LEAF, 1.0); var o = o0; var d = d0; var inv = one_over(d0); var item = 0u;
  var held = 0u; var at = shot.tree; var clear = 1.0;
  if (gap(nodes[at], o, inv, best.t) == FAR) { return best; }
  loop {
    let n = nodes[at]; var down = false;
    if (n.b == 0u) {
      let p = gap(nodes[n.a], o, inv, best.t); let q = gap(nodes[n.a + 1u], o, inv, best.t);
      if (p < FAR || q < FAR) {
        let first = select(n.a, n.a + 1u, q < p); at = first; down = true;
        if (p < FAR && q < FAR) { later[held] = select(n.a + 1u, n.a, q < p); held++; }
      }
    } else if (n.b == LEAF) { // into one item: the line is turned to stand as the item does
      item = n.a; let m = items[item]; let turn = transpose(mat3x3f(m.square[0].xyz, m.square[1].xyz, m.square[2].xyz));
      o = turn * (o0 - m.place[3].xyz); d = turn * d0; inv = one_over(d); clear = m.tint.a;
      later[held] = LEAF; held++; at = bitcast<u32>(m.square[3].x); down = at != LEAF && gap(nodes[at], o, inv, best.t) < FAR;
    } else {
      for (var i = n.a; i < n.a + n.b; i++) {
        let t = tris[i]; let p = cross(d, t.f); let det = dot(t.e, p); let w = whose[i];
        if (det == 0.0 || (!shade && det < 0.0 && (w & 0x1000000u) == 0u) || (shade && (w & 0x8000000u) != 0u)) { continue; }
        let s = o - t.a; let u = dot(s, p) / det; if (u < 0.0 || u > 1.0) { continue; }
        let q = cross(s, t.e); let v1 = dot(d, q) / det; if (v1 < 0.0 || u + v1 > 1.0) { continue; }
        let far = dot(t.f, q) / det; if (far <= 0.0 || far >= best.t) { continue; }
        if ((w & 0x6000000u) != 0u) {
          let k = paints[w & 0xffffffu]; let e = 1.0 - u - v1;
          let a = k.base.a * clear * paint_at(k.maps.x, corner_uv(t.i) * e + corner_uv(t.j) * u + corner_uv(t.k) * v1, false, k.how).a
            * (corners[t.i * 12u + 11u] * e + corners[t.j * 12u + 11u] * u + corners[t.k * 12u + 11u] * v1);
          if (a <= 0.0 || a < k.cut) { continue; }
        }
        best = Met(far, u, v1, i, item, sign(det)); if (shade) { return best; }
      }
    }
    if (down) { continue; }
    loop { // the next thing still worth a look
      if (held == 0u) { return best; }
      held--; at = later[held];
      if (at == LEAF) { o = o0; d = d0; inv = one_over(d0); continue; }
      if (gap(nodes[at], o, inv, best.t) < FAR) { break; }
    }
  }
  return best;
}
fn off(p: vec3f, d: vec3f, n0: vec3f) -> vec3f { // a point just off the surface, on the side d goes to
  let n = select(-n0, n0, dot(d, n0) >= 0.0); let k = vec3i(256.0 * n);
  let q = bitcast<vec3f>(bitcast<vec3i>(p) + select(k, -k, p < vec3f(0.0)));
  return select(q, p + n / 65536.0, abs(p) < vec3f(1.0 / 32.0));
}

// ---- a surface
struct Face { at: vec3f, flat_n: vec3f, n: vec3f, base: vec3f, solid: f32, rough: f32, metal: f32, glow: vec3f, clear: f32, glass: bool, bend: f32, thick: bool, inside: bool, murk: vec4f }
fn face(m: Met, away: vec3f, blur: f32) -> Face {
  let t = tris[m.tri]; let k = paints[whose[m.tri] & 0xffffffu]; let it = items[m.item]; let see = (whose[m.tri] & 0x4000000u) != 0u;
  let w = vec3f(1.0 - m.u - m.v, m.u, m.v); let c = vec3u(t.i, t.j, t.k) * 12u;
  var n = vec3f(0.0); var tone = vec4f(0.0); var uv = vec2f(0.0); var uvs: array<vec2f, 3>;
  for (var i = 0; i < 3; i++) {
    let b = c[i]; n += w[i] * vec3f(corners[b + 3u], corners[b + 4u], corners[b + 5u]); uvs[i] = vec2f(corners[b + 6u], corners[b + 7u]);
    uv += w[i] * uvs[i]; tone += w[i] * vec4f(corners[b + 8u], corners[b + 9u], corners[b + 10u], corners[b + 11u]);
  }
  let square = mat3x3f(it.square[0].xyz, it.square[1].xyz, it.square[2].xyz); var f: Face;
  f.at = (it.place * vec4f(t.a + t.e * m.u + t.f * m.v, 1.0)).xyz; f.flat_n = normalize(square * cross(t.e, t.f)) * m.side; n = normalize(square * n);
  if (k.maps.z > 1u && k.bump > 0.0) {
    let bent = paint_at(k.maps.z, uv, false, k.how).xyz * 2.0 - 1.0; let e = (it.place * vec4f(t.e, 0.0)).xyz; let g = (it.place * vec4f(t.f, 0.0)).xyz;
    let a = uvs[1] - uvs[0]; let b = uvs[2] - uvs[0]; let p = cross(g, n); let q = cross(n, e);
    let x = p * a.x + q * b.x; let y = p * a.y + q * b.y; let det = max(dot(x, x), dot(y, y));
    if (det > 0.0) { let s = inverseSqrt(det); n = normalize(x * s * bent.x * k.bump + y * s * bent.y * k.bump + n * bent.z); }
  }
  n *= m.side; let facing = dot(n, away);
  if (facing <= 1e-6) { let p = n - facing * away; let l = length(p); n = select(f.flat_n, 1e-6 * away + p / max(l, 1e-9), l > 1e-6); }
  f.n = n; let base = paint_at(k.maps.x, uv, true, k.how) * k.base * tone * vec4f(it.tint.rgb, select(1.0, it.tint.a, see)); let orm = paint_at(k.maps.y, uv, false, k.how);
  f.base = base.rgb; f.solid = select(1.0, base.a, see); f.metal = max(k.metal, 0.0) * orm.b; f.rough = clamp(k.rough * orm.g, max(0.001, blur), 1.0);
  f.glow = paint_at(k.maps.w, uv, true, k.how).rgb * k.glow; f.clear = 0.0; f.glass = false;
  if (k.through.x > 0.0) { f.clear = k.through.x * paint_at(k.clear_map, uv, false, k.how).r * (1.0 - f.metal); f.bend = k.through.y; f.thick = k.through.w > 0.0; f.inside = m.side < 0.0; f.murk = k.murk; }
  return f;
}
fn stand(n: vec3f) -> mat3x3f { // a frame that stands on a surface
  let s = select(-1.0, 1.0, n.z >= 0.0); let a = -1.0 / (s + n.z); let b = n.x * n.y * a;
  return mat3x3f(vec3f(1.0 + s * n.x * n.x * a, s * b, -s * n.x), vec3f(b, s + n.y * n.y * a, -n.y), n);
}
fn shine_share(f: Face, nv: f32) -> f32 { // how often a ray is sent the way of the shine
  let s = 1.0 - nv * nv; let t = sqrt(max(0.0, 1.0 - s / 2.25)); let p = (nv - t / 1.5) / (nv + t / 1.5); let q = (nv / 1.5 - t) / (nv / 1.5 + t);
  return f.metal + (1.0 - f.metal) * 0.5 * (p * p + q * q);
}
// ---- glass. A thin wall lets light straight through, a little spread; thick glass bends it (see follow)
struct Spread { much: f32, sure: f32 } // of light mirrored by tiny faces, and how likely half_way is to pick it
fn mirrored_by(o: vec3f, l: vec3f, a: f32) -> Spread {
  let a2 = a * a; let nv = max(o.z, 0.001); let nl = max(l.z, 0.001); let h = normalize(o + l); let den = h.z * h.z * a2 + dot(h.xy, h.xy); let d = a2 / (PI * den * den);
  let gv = sqrt(a2 + (1.0 - a2) * nv * nv); let fab = split(sqrt(a), nv); return Spread(d * 0.5 / (nl * gv + nv * sqrt(a2 + (1.0 - a2) * nl * nl)) / max(fab.x + fab.y, 0.00001) * l.z, d * 2.0 * nv / (nv + gv) / (4.0 * nv));
}
fn thin_spread(f: Face) -> f32 { let b = f.bend; return clamp(f.rough * f.rough * sqrt(max(3.4 * (b - 1.0) * (b - 0.5) * (b - 0.5) / (b * b * b), 0.0)), 0.000001, 1.0); }
fn glass_mirrors(f: Face, c: f32) -> f32 {
  if (f.thick && f.inside) { let s = f.bend * f.bend * (1.0 - c * c); if (s >= 1.0) { return 1.0; } let q = sqrt(1.0 - s); let x = (f.bend * c - q) / (f.bend * c + q); let y = (f.bend * q - c) / (f.bend * q + c); return 0.5 * (x * x + y * y); }
  let f0 = pow((f.bend - 1.0) / (f.bend + 1.0), 2.0); return f0 + (1.0 - f0) * pow(1.0 - saturate(c), 5.0);
}
fn glass(f: Face, o: vec3f, l: vec3f) -> vec4f {
  if (l.z > 0.0) { let s = mirrored_by(o, l, f.rough * f.rough); let k = glass_mirrors(f, select(dot(o, normalize(o + l)), o.z, !f.thick)); return vec4f(vec3f(s.much), s.sure) * k; }
  if (f.thick || l.z == 0.0) { return vec4f(0.0); }
  let s = mirrored_by(o, vec3f(l.xy, -l.z), thin_spread(f)); return vec4f(f.base * s.much, s.sure) * (1.0 - glass_mirrors(f, o.z));
}
fn through_glass(f: Face, o: vec3f, which: f32, r: vec2f) -> vec3f {
  let h = half_way(o, f.rough * f.rough, r); let l = -reflect(o, h); if (which < glass_mirrors(f, select(dot(o, h), o.z, !f.thick))) { return l; }
  if (f.thick) { let b = refract(-o, h, select(1.0 / f.bend, f.bend, f.inside)); return select(b, l, all(b == vec3f(0.0))); }
  let q = -reflect(o, half_way(o, thin_spread(f), r)); return vec3f(q.xy, -q.z);
}
// What goes from l to o, times how steeply l comes in, and how likely `sent` is to pick l. Both stand in the surface's frame.
fn turned(f: Face, o: vec3f, l: vec3f) -> vec4f {
  if (f.glass) { return glass(f, o, l); }
  if (l.z <= 0.0) { return vec4f(0.0); }
  let a2 = f.rough * f.rough * f.rough * f.rough; let nv = max(o.z, 0.001); let nl = max(l.z, 0.001); let h = normalize(o + l); let vh = saturate(dot(o, h));
  let den = h.z * h.z * a2 + dot(h.xy, h.xy); let spread = a2 / (PI * den * den);
  let gv = sqrt(a2 + (1.0 - a2) * nv * nv); let vis = 0.5 / (nl * gv + nv * sqrt(a2 + (1.0 - a2) * nl * nl)); let once = spread * vis;
  let fab = split(f.rough, nv); let whole = max(fab.x + fab.y, 0.00001); let more = (1.0 - whole) / whole; let kick = pow(1.0 - vh, 5.0);
  let metal = once * (1.0 + f.base * more) * (f.base + (1.0 - f.base) * kick); let lift = 1.0 + 0.04 * more; let plain = once * lift * (0.04 + 0.96 * kick);
  let c = mix(vec3f(plain), metal, f.metal) + (1.0 - f.metal) * (1.0 - (0.04 * fab.x + fab.y) * lift) * f.base / PI;
  let share = shine_share(f, nv); return vec4f(c * l.z, share * spread * 2.0 * nv / (nv + gv) / (4.0 * nv) + (1.0 - share) * l.z / PI);
}
fn sent(f: Face, o: vec3f, which: f32, r: vec2f) -> vec3f {
  if (f.glass) { return through_glass(f, o, which, r); }
  if (which >= shine_share(f, max(o.z, 0.001))) { let s = sqrt(r.x); let a = r.y * 2.0 * PI; return vec3f(s * cos(a), s * sin(a), sqrt(max(0.0, 1.0 - r.x))); }
  return -reflect(o, half_way(o, f.rough * f.rough, r));
}
fn half_way(o: vec3f, k: f32, r: vec2f) -> vec3f { // a tiny face that mirrors, one that can be seen from o
  let e = normalize(vec3f(k * o.xy, o.z)); let side = select(vec3f(1.0, 0.0, 0.0), normalize(cross(e, vec3f(0.0, 0.0, 1.0))), e.z < 0.9999); let up = cross(side, e);
  let s = sqrt(r.x); let a = 1.0 / (1.0 + e.z); let turn = select(PI + (r.y - a) / (1.0 - a) * PI, r.y / a * PI, r.y < a);
  let x = s * cos(turn); let y = s * sin(turn) * select(e.z, 1.0, r.y < a); let q = x * side + y * up + sqrt(max(0.0, 1.0 - x * x - y * y)) * e;
  return normalize(vec3f(k * q.xy, max(0.0, q.z)));
}

// ---- where light comes from
fn around_all(d: vec3f) -> vec3f { if (v.air.w > 0.0) { return photo(d); } return mix(v.earth, v.sky, saturate(0.5 + 0.75 * d.y)) / PI; }
fn no_more(c: vec3f, deep: u32) -> vec3f { // one lucky path may not leave a bright dot
  let s = c.r + c.g + c.b; return c * select(1.0, 4.5 / s, deep > 1u && s > 4.5);
}
struct Ray { d: vec3f, sure: f32 }
fn bright_sure(uv: vec2f) -> f32 { // how likely bright_way is to go here
  let size = vec2f(textureDimensions(bright_map)); let last = i32(textureNumLevels(bright_map)) - 1; let all = textureLoad(bright_map, vec2i(0), last).r; if (all <= 0.0) { return 0.0; }
  return textureLoad(bright_map, vec2i(min(uv * size, size - 1.0)), 0).r / all * size.x * size.y / (2.0 * PI * PI * max(sin(uv.y * PI), 1e-5));
}
fn bright_way(r0: vec2f) -> Ray { // toward the light parts of the sky more often: down through the sums, each time into one of four
  var r = r0; var at = vec2i(0); let size = vec2f(textureDimensions(bright_map));
  for (var level = i32(textureNumLevels(bright_map)) - 2; level >= 0; level--) {
    at *= 2; let tall = textureDimensions(bright_map, level).y > 1u || at.y > 0; var c = vec4f(textureLoad(bright_map, at, level).r, textureLoad(bright_map, at + vec2i(1, 0), level).r, 0.0, 0.0);
    if (tall) { c.z = textureLoad(bright_map, at + vec2i(0, 1), level).r; c.w = textureLoad(bright_map, at + vec2i(1, 1), level).r; }
    let left = c.x + c.z; let right = c.y + c.w; let p = left / max(left + right, 1e-30); var a = vec2f(c.x, c.z);
    if (r.x < p) { r.x /= p; } else { r.x = (r.x - p) / max(1.0 - p, 1e-30); at.x++; a = vec2f(c.y, c.w); }
    let q = a.x / max(a.x + a.y, 1e-30); if (r.y < q) { r.y /= q; } else { r.y = (r.y - q) / max(1.0 - q, 1e-30); at.y++; }
  }
  let uv = (vec2f(at) + min(r, vec2f(0.9999))) / size; let t = (uv.x - 0.5 - v.air.x) * 2.0 * PI; let s = sin(uv.y * PI);
  return Ray(vec3f(s * cos(t), cos(uv.y * PI), s * sin(t)), bright_sure(uv));
}
fn better(a: f32, b: f32) -> f32 { return a * a / (a * a + b * b); }
struct Way { light: vec3f, solid: f32 } // solid 0: past everything
fn depth(p: vec3f) -> f32 { let d = dot(p - v.eye, v.forward) * v.thick; return exp(-d * d); }
// Light along one line from the eye. level: for what a pool mirrors, the height of the water.
fn follow(o0: vec3f, d0: vec3f, first: Met, mirrored: bool) -> Way {
  var o = o0; var d = d0; var m = first; var got = vec3f(0.0); var left = vec3f(1.0); var likely = 0.0; var least = 1.0; var skipped = 0u; var haze = 1.0; var clear = true;
  let sun_part = 2.0 * PI * (1.0 - v.disc); let sun_sure = 1.0 / sun_part; let sun_frame = stand(v.to_sun);
  for (var deep = 0u; deep < 4u;) {
    let dim = 16u + (deep + skipped) * 8u;
    if (m.item == LEAF) {
      if (clear) { break; }
      var c = around_all(d); if (v.air.w > 0.0) { c *= better(likely, bright_sure(photo_uv(d))); }
      got += no_more(c * left, deep);
      if (dot(d, v.to_sun) > v.disc) { got += no_more(v.sunlight * sun_sure * left * better(likely, sun_sure), deep); }
      break;
    }
    var f = face(m, -d, sqrt(saturate(1.0 - 2.0 * least)) * 0.5); let some = pair(dim);
    if (some.x > f.solid) {
      if (skipped >= 5u) { break; }
      skipped++; o = off(f.at, d, f.flat_n); m = meet(o, d, FAR, false); continue;
    }
    if (clear) { var p = f.at; if (mirrored) { p.y = 2.0 * v.pool.x - p.y; } haze = depth(p); clear = false; }
    if (f.clear > 0.0) { f.glass = pair(dim + 5u).x < f.clear; if (f.thick && f.inside && f.murk.w > 0.0) { left *= pow(f.murk.rgb, vec3f(distance(o, f.at) / f.murk.w)); } }
    got += no_more(left * f.glow, deep);
    let t = stand(f.n); let away = -d * t;
    // straight to the sun, somewhere on its disc
    let r = pair(dim + 1u); let up = 1.0 - r.x * (1.0 - v.disc); let wide = sqrt(max(0.0, 1.0 - up * up)); let l = sun_frame * vec3f(wide * cos(2.0 * PI * r.y), wide * sin(2.0 * PI * r.y), up);
    let b = turned(f, away, l * t);
    if (b.w > 0.0 && any(v.sunlight > vec3f(0.0)) && meet(off(f.at, l, f.flat_n), l, FAR, true).item == LEAF) { got += no_more(left * b.rgb * v.sunlight * better(sun_sure, b.w), deep + 1u); }
    // to one lamp, the likelier the more it gives here
    let count = u32(v.pool.w);
    if (count > 0u) {
      var all = 0.0; var gives: array<f32, 12>;
      for (var i = 0u; i < count; i++) { let a = lamp_at(i, f.at); gives[i] = a.w * dot(v.lamps[i].power, vec3f(0.2126, 0.7152, 0.0722)); all += gives[i]; }
      if (all > 0.0) {
        var pick = pair(dim + 2u).x * all; var i = 0u; while (i + 1u < count && pick >= gives[i]) { pick -= gives[i]; i++; }
        let a = lamp_at(i, f.at); let was = f.rough; f.rough = max(was, 0.06); var e = turned(f, away, a.xyz * t); f.rough = was; // a lamp has no size, so what is smooth may not mirror it as one endless point
        if (f.glass && dot(a.xyz, f.n) < 0.0) { e *= smoothstep(0.1, 0.3, was); } // nor may clear glass show what nothing else does
        if (e.w > 0.0 && gives[i] > 0.0 && meet(off(f.at, a.xyz, f.flat_n), a.xyz, distance(v.lamps[i].place, f.at) * 0.99999, true).item == LEAF) { got += no_more(left * e.rgb * v.lamps[i].power * a.w * all / gives[i], deep + 1u); }
      }
    }
    if (v.air.w > 0.0) {
      let s = bright_way(pair(dim + 4u)); let e = turned(f, away, s.d * t);
      if (e.w > 0.0 && s.sure > 0.0 && meet(off(f.at, s.d, f.flat_n), s.d, FAR, true).item == LEAF) { got += no_more(left * e.rgb * photo(s.d) * better(s.sure, e.w) / s.sure, deep + 1u); }
    }
    var next = sent(f, away, some.y, pair(dim + 3u)); let way = t * next; let below = dot(way, f.flat_n);
    d = way; if (next.z > 0.0 && below < 0.0) { d = normalize(way - 2.0 * below * f.flat_n); next = d * t; }
    if (f.glass && f.thick && next.z < 0.0) { if (dot(d, f.flat_n) > 0.0) { break; } left *= f.base; likely = 1e10; deep++; }
    else { let g = turned(f, away, next); if (g.w <= 0.0) { break; } left *= g.rgb / g.w; likely = g.w; least = min(least, g.w); deep++; }
    if (max(left.r, max(left.g, left.b)) <= 0.0) { break; }
    o = off(f.at, d, f.flat_n);
    if (deep == 4u) { if (meet(o, d, FAR, true).item == LEAF) { got += no_more(around_all(d) * left * select(1.0, better(likely, bright_sure(photo_uv(d))), v.air.w > 0.0), deep); } break; } // the last line only asks whether it sees the sky
    m = meet(o, d, FAR, false);
  }
  return Way(select(mix(v.fog, got, haze), vec3f(0.0), clear), select(1.0, 0.0, clear));
}
fn behind(d: vec3f) -> vec3f {
  if (v.back == 4.0) { return painted_sky(d); }
  if (v.back == 5.0) { // blurred as something rough mirrors it
    if (v.air.z <= 0.0) { return photo(d); }
    let level = v.air.z * 5.0; let dot = 1.0 / vec2f(textureDimensions(shine_map, u32(level + 0.5))); // spread over a dot, so none of them shows
    return textureSampleLevel(shine_map, photo_edge, photo_uv(d) + (pair(2u) + pair(3u) - 1.0) * dot * 0.5, level).rgb * v.air.y;
  }
  if (v.back == 1.0) { return v.top; }
  return mix(v.low, v.top, smoothstep(-0.02, 0.55, d.y));
}
fn over_sky(w: Way, d: vec3f) -> vec4f {
  if (v.back == 3.0) { return vec4f(w.light, w.solid); }
  return vec4f(mix(behind(d), w.light, w.solid), 1.0);
}
@compute @workgroup_size(8, 8) fn trace_cs(@builtin(global_invocation_id) id: vec3u) {
  let px = vec2u(id.x, id.y + shot.start); if (px.x >= shot.w || id.y >= shot.rows) { return; }
  let place = px.y * shot.w + px.x; seed = mixed(place + 1u);
  let at = (vec2f(px) + pair(0u)) / vec2f(f32(shot.w), f32(shot.h)) * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0);
  let q = v.unlook * vec4f(at, 1.0, 1.0); let p = q.xyz / q.w; let level = v.flat_view > 0.0;
  var d = select(normalize(p - v.eye), v.forward, level); var o = select(v.eye, p, level); var m: Met;
  if (v.lens.x > 0.0) { // from somewhere on the lens, through what is sharp. What would blur too much goes through a smaller one
    let r = pair(14u); let sharp = o + d * (v.lens.y / dot(d, v.forward)); let from_o = o; let k = v.lens.x * sqrt(r.x); let a = r.y * 2.0 * PI; var less = 1.0;
    let side = (vec3f(v.turn[0].x, v.turn[1].x, v.turn[2].x) * cos(a) + vec3f(v.turn[0].y, v.turn[1].y, v.turn[2].y) * sin(a)) * k;
    for (var i = 0; i < 2; i++) {
      o = from_o + side * less; d = normalize(sharp - o); m = meet(o, d, FAR, false); let far = dot(o + d * min(m.t, 1e9) - v.eye, v.forward);
      let blur = abs(far - v.lens.y) / max(far, 0.001) * v.lens.z; if (blur <= 1.0) { break; } less = 1.0 / blur;
    }
  } else { m = meet(o, d, FAR, false); }
  var c: vec4f;
  let t = (v.pool.x - o.y) / d.y; let on = o + d * t; let far = (on.xz - v.pool_at.xy) / v.pool_at.zw;
  if (v.pool_color.a > 0.0 && d.y < 0.0 && t > 0.0 && t < m.t && select(max(abs(far.x), abs(far.y)), length(far), v.pool.y > 0.0) <= 1.0) {
    let slope = ripples(on.xz);
    let n = normalize(vec3f(-slope.x, 1.0, -slope.y)); let mirror = pow(1.0 - saturate(dot(-d, n)), 5.0) * 0.965 + 0.035; let r = pair(1u);
    if (r.x < (1.0 - v.pool_color.a) * (1.0 - mirror)) { c = over_sky(follow(o, d, m, false), d); }
    else {
      var w = water_color(n);
      if (r.y < mirror) { let e = vec3f(d.x, -d.y, d.z); let s = on + vec3f(0.0, 0.0001, 0.0); w = over_sky(follow(s, e, meet(s, e, FAR, false), true), e).rgb; }
      w += water_glint(n, d);
      c = vec4f(mix(v.fog, w, depth(on)), 1.0);
    }
  } else { c = over_sky(follow(o, d, m, false), d); }
  sum[place + shot.level * shot.w * shot.h] += c;
}

// ---- clean: the samples were gathered in two halves. Where they differ is noise, and each half says which dots
// around a dot of the other half look the same, so that those may be averaged (non-local means, two buffers)
fn half_at(p: vec2i, half: u32) -> vec3f {
  let q = vec2u(clamp(p, vec2i(0), vec2i(i32(shot.w), i32(shot.h)) - 1)); let n = select(shot.level, shot.turn - shot.level, half == 1u);
  return sum[(half * shot.h + q.y) * shot.w + q.x].rgb / f32(n);
}
fn noise_at(p: vec2i) -> f32 { let q = vec2u(clamp(p, vec2i(0), vec2i(i32(shot.w), i32(shot.h)) - 1)); return sum[q.y * shot.w + q.x].a; }
@compute @workgroup_size(8, 8) fn noise_cs(@builtin(global_invocation_id) id: vec3u) { // how noisy a half is here, kept in the first half's a
  let p = vec2u(id.x, id.y + shot.start); if (p.x >= shot.w || id.y >= shot.rows) { return; }
  var n = 0.0; for (var y = -1; y < 2; y++) { for (var x = -1; x < 2; x++) { let q = vec2i(p) + vec2i(x, y); let d = half_at(q, 0u) - half_at(q, 1u); n += dot(d, d); } }
  let at = p.y * shot.w + p.x; sum[at + shot.w * shot.h].a += sum[at].a; sum[at].a = n / 54.0;
}
@compute @workgroup_size(8, 8) fn clean_cs(@builtin(global_invocation_id) id: vec3u) {
  let p = vec2i(vec2u(id.x, id.y + shot.start)); if (id.x >= shot.w || id.y >= shot.rows) { return; }
  let here = noise_at(p); let place = u32(p.y) * shot.w + id.x; var c = array(half_at(p, 0u), half_at(p, 1u)); var all = vec2f(1.0);
  if (here > 1e-9) {
    for (var y = -6; y < 7; y++) { for (var x = -6; x < 7; x++) {
      let q = p + vec2i(x, y); if ((x == 0 && y == 0) || any(q < vec2i(0)) || q.x >= i32(shot.w) || q.y >= i32(shot.h)) { continue; }
      var d = vec2f(0.0);
      for (var j = -1; j < 2; j++) { for (var i = -1; i < 2; i++) {
        let k = vec2i(i, j); let a = noise_at(p + k); let b = noise_at(q + k); let e = half_at(p + k, 0u) - half_at(q + k, 0u); let f = half_at(p + k, 1u) - half_at(q + k, 1u);
        d += (vec2f(dot(e, e), dot(f, f)) / 3.0 - (a + min(a, b))) / (1e-10 + 0.25 * (a + b));
      } }
      let w = exp(-max(d / 9.0, vec2f(0.0))) * min(1.0, 30.0 * (here + 1e-5) / max(noise_at(q), 1e-9)); // one dot that shines may not spread
      c[0] += w.y * half_at(q, 0u); c[1] += w.x * half_at(q, 1u); all += w.yx;
    } }
  }
  let n = shot.w * shot.h; let k = f32(shot.level) / f32(shot.turn); sum[place + 2u * n] = vec4f(mix(c[1] / all.y, c[0] / all.x, k), sum[place + n].a / f32(shot.turn));
}

// ---- the finish: a glow around what is bright, the tone curve, then darker corners, colour and contrast
@group(1) @binding(0) var from_sheet: texture_2d<f32>;
@group(1) @binding(1) var to_sheet: texture_storage_2d<rgba16float, write>;
fn light_at(x: u32, y: u32) -> vec4f { return sum[(2u * shot.h + min(y, shot.h - 1u)) * shot.w + min(x, shot.w - 1u)]; }
@compute @workgroup_size(8, 8) fn bright_cs(@builtin(global_invocation_id) id: vec3u) {
  let size = textureDimensions(to_sheet); if (any(id.xy >= size)) { return; }
  let p = id.xy * 2u; let c = (light_at(p.x, p.y) + light_at(p.x + 1u, p.y) + light_at(p.x, p.y + 1u) + light_at(p.x + 1u, p.y + 1u)) * 0.25;
  let k = smoothstep(v.glow.y, v.glow.y + 0.01, dot(c.rgb, vec3f(0.2126, 0.7152, 0.0722)));
  textureStore(to_sheet, id.xy, vec4f(c.rgb * k, 1.0));
}
fn wide_blur(id: vec2u, way: vec2f) {
  let size = textureDimensions(to_sheet); if (any(id >= size)) { return; }
  let at = (vec2f(id) + 0.5) / vec2f(size); let one = way / vec2f(size); let n = 6 + i32(shot.level) * 4; let s = f32(n) / 3.0; let k = 0.39894 / s;
  var c = textureSampleLevel(from_sheet, smooth_edge, at, 0.0).rgb * k;
  for (var i = 1; i < n; i++) { let w = k * exp(-0.5 * f32(i * i) / (s * s)); c += w * (textureSampleLevel(from_sheet, smooth_edge, at + one * f32(i), 0.0).rgb + textureSampleLevel(from_sheet, smooth_edge, at - one * f32(i), 0.0).rgb); }
  textureStore(to_sheet, id, vec4f(c, 1.0));
}
@compute @workgroup_size(8, 8) fn wide_cs(@builtin(global_invocation_id) id: vec3u) { wide_blur(id.xy, vec2f(1.0, 0.0)); }
@compute @workgroup_size(8, 8) fn high_cs(@builtin(global_invocation_id) id: vec3u) { wide_blur(id.xy, vec2f(0.0, 1.0)); }
@group(1) @binding(2) var glow0: texture_2d<f32>;
@group(1) @binding(3) var glow1: texture_2d<f32>;
@group(1) @binding(4) var glow2: texture_2d<f32>;
@group(1) @binding(5) var glow3: texture_2d<f32>;
@group(1) @binding(6) var glow4: texture_2d<f32>;
@group(1) @binding(7) var<storage, read_write> done: array<u32>;
@compute @workgroup_size(8, 8) fn finish_cs(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= shot.w || id.y >= shot.h) { return; }
  let uv = (vec2f(id.xy) + 0.5) / vec2f(f32(shot.w), f32(shot.h)); var c = light_at(id.x, id.y);
  if (v.glow.x > 0.0) {
    let k = mix(vec2f(1.0, 0.8), vec2f(0.2, 0.4), v.glow.z); let q = mix(vec3f(0.6, 0.4, 0.2), vec3f(0.6, 0.8, 1.0), v.glow.z);
    c += vec4f(v.glow.x * (textureSampleLevel(glow0, smooth_edge, uv, 0.0).rgb * k.x + textureSampleLevel(glow1, smooth_edge, uv, 0.0).rgb * k.y + textureSampleLevel(glow2, smooth_edge, uv, 0.0).rgb * q.x
      + textureSampleLevel(glow3, smooth_edge, uv, 0.0).rgb * q.y + textureSampleLevel(glow4, smooth_edge, uv, 0.0).rgb * q.z), 0.0);
  }
  done[id.y * ((shot.w + 63u) & ~63u) + id.x] = pack4x8unorm(vec4f(graded(shown(neutral(c.rgb * v.exposure)), uv), c.a));
}
