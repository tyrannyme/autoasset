// The solid things: models read from a file, and plates made here.
export async function read(url) {
  const r = await fetch(url);
  if (!r.ok) throw Error(url);
  let data = new Uint8Array(await r.arrayBuffer());
  // some servers unpack .gz by themselves
  if (data[0] === 31 && data[1] === 139)
    data = new Uint8Array(
      await new Response(
        new Blob([data]).stream().pipeThrough(new DecompressionStream("gzip")),
      ).arrayBuffer(),
    );
  const n = new DataView(data.buffer).getUint32(0, true),
    h = JSON.parse(new TextDecoder().decode(data.subarray(4, 4 + n)));
  let at = 4 + n;
  const planes = (T, k) => {
    const flat = new T(data.buffer.slice(at, (at += h.v * k * T.BYTES_PER_ELEMENT))),
      out = new T(h.v * k);
    for (let p = 0; p < k; p++) for (let i = 0; i < h.v; i++) out[i * k + p] = flat[p * h.v + i];
    return out;
  };
  const P = planes(Int16Array, 4),
    N = planes(Int16Array, 4),
    C = planes(Uint8Array, 4),
    U = h.uv ? planes(Uint16Array, 2) : null;
  const I = new Uint16Array(data.buffer.slice(at, at + h.i * 2)),
    D = new Int16Array(I.buffer);
  for (let i = 1; i < h.i; i++) I[i] = I[i - 1] + D[i];
  const pos = new Float32Array(h.v * 3);
  for (let i = 0; i < h.v; i++) for (let k = 0; k < 3; k++) pos[i * 3 + k] = P[i * 4 + k] / 32767;
  return { ...h, P, N, C, U, I, pos };
}

// What a surface is made of: the fourth colour number
export const DARK = 10,
  EDGE = 11,
  TINT = 12,
  SCREEN = 13,
  LABEL = 14,
  METAL = 15;
const plain = {
  [DARK]: [30, 31, 34],
  [EDGE]: [200, 202, 206],
  [TINT]: [255, 255, 255],
  [SCREEN]: [0, 0, 0],
  [LABEL]: [0, 0, 0],
  [METAL]: [120, 122, 126],
};

const build = (color) => {
  const tone = color
    ? { ...plain, [TINT]: [1, 3, 5].map((i) => parseInt(color.slice(i, i + 2), 16)) }
    : plain;
  const P = [],
    N = [],
    C = [],
    U = [],
    I = [];
  return {
    P,
    N,
    C,
    U,
    I,
    add(p, n, m, u = [0, 0]) {
      P.push(...p);
      N.push(...n);
      C.push(...tone[m], m);
      U.push(...u);
      return P.length / 3 - 1;
    },
    done() {
      const pos = new Float32Array(P);
      return {
        v: pos.length / 3,
        i: I.length,
        pos,
        P: pos,
        N: new Float32Array(N),
        C: new Uint8Array(C),
        U: new Float32Array(U),
        I: new Uint16Array(I),
        loose: true,
      };
    },
  };
};

// A flat plate with slightly soft corners (r) and an eased edge (e), as a machined thing has.
// It lies in x and y, and faces +z; `flip` faces it to −z instead.
export function plate({
  w,
  h,
  d,
  r = 0.03,
  e = 0.008,
  front = DARK,
  back = DARK,
  edge = EDGE,
  at = [0, 0, 0],
  flip,
}) {
  const b = build(),
    ring = [],
    S = 6,
    E = 4;
  for (const [cx, cy, a] of [
    [1, 1, 0],
    [-1, 1, 1],
    [-1, -1, 2],
    [1, -1, 3],
  ])
    for (let i = 0; i <= S; i++) {
      const t = ((a + i / S) * Math.PI) / 2;
      ring.push([cx * (w - r), cy * (h - r), Math.cos(t), Math.sin(t)]);
    }
  const k = flip ? -1 : 1;
  const put = (x, y, z, n, m) =>
    b.add([x * k + at[0], y + at[1], z * k + at[2]], [n[0] * k, n[1], n[2] * k], m, [
      (x / w) * 0.5 + 0.5,
      0.5 - (y / h) * 0.5,
    ]);
  const rows = [];
  for (const s of [1, -1])
    for (let j = 0; j <= E; j++) {
      const t = (((s > 0 ? E - j : j) / E) * Math.PI) / 2,
        out = Math.cos(t),
        up = Math.sin(t) * s;
      rows.push(
        ring.map(([x, y, c, n]) =>
          put(
            x + c * (r - e + e * out),
            y + n * (r - e + e * out),
            (d - e) * s + e * up,
            [c * out, n * out, up],
            edge,
          ),
        ),
      );
    }
  const n = ring.length;
  for (let j = 0; j < rows.length - 1; j++)
    for (let i = 0; i < n; i++) {
      const a = rows[j][i],
        c = rows[j][(i + 1) % n],
        f = rows[j + 1][i],
        g = rows[j + 1][(i + 1) % n];
      b.I.push(a, f, c, c, f, g);
    }
  for (const [s, m] of [
    [1, front],
    [-1, back],
  ]) {
    const mid = put(0, 0, d * s, [0, 0, s], m),
      v = ring.map(([x, y, c, q]) => put(x + c * (r - e), y + q * (r - e), d * s, [0, 0, s], m));
    for (let i = 0; i < n; i++) {
      const [a, c] = s > 0 ? [i, (i + 1) % n] : [(i + 1) % n, i];
      b.I.push(mid, v[a], v[c]);
    }
  }
  return b.done();
}

// The handle: a square plate, side 2, whose lower right corner is bent towards you. `fold` 0 is flat, 1 is folded in half.
export function bent(fold, { d = 0.05, r = 0.1, e = 0.022, color = "#ffffff" } = {}) {
  const b = build(color),
    D = 2 * Math.SQRT2,
    bend = 2.62,
    rho = 0.15,
    crease = D - (fold * D) / 2;
  const start = crease - (rho * bend) / 2,
    stop = crease + (rho * bend) / 2,
    end = r * (Math.SQRT2 - 1);
  const wide = (u) => {
    // half the width of a square with round corners, u along its diagonal
    const a = Math.min(u, D - u),
      k = r / Math.SQRT2; // round until here
    if (a < end) return 0;
    return a < r * Math.SQRT2 - k
      ? Math.sqrt(Math.max(0, r * r - (r * Math.SQRT2 - a) ** 2))
      : a > D / 2 - (r * Math.SQRT2 - r)
        ? Math.min(a, D / 2 - (r * Math.SQRT2 - r))
        : a;
  };
  const us = [];
  for (let i = 0; i <= 12; i++)
    us.push(
      end + (r * Math.SQRT2 - r / Math.SQRT2 - end) * (1 - Math.cos(((i / 12) * Math.PI) / 2)),
    );
  const all = [...us, ...us.map((u) => D - u), D / 2, D / 2 - 0.08, D / 2 + 0.08];
  for (let i = 0; i <= 18; i++) all.push(start + ((stop - start) * i) / 18);
  const line = [
    ...new Set(all.filter((u) => u >= end && u <= D - end).map((u) => +u.toFixed(5))),
  ].sort((a, b) => a - b);
  const path = (u) => {
    if (u < start) return [u, 0, 0];
    const t = Math.min(1, (u - start) / (stop - start)) * bend,
      x = start + rho * Math.sin(t),
      z = rho * (1 - Math.cos(t)),
      rest = Math.max(0, u - stop);
    return [x + Math.cos(t) * rest, z + Math.sin(t) * rest, t];
  };
  // around the edge: face, eased edge, back
  const q = Math.SQRT1_2;
  const around = []; // [across: 1 at the rim minus this, height, normal across, normal up, material]
  const F = METAL,
    B = TINT;
  around.push(
    [1, d, 0, 1, F],
    [e, d, 0, 1, F],
    [e, d, 0.1, 0.99, EDGE],
    [e * 0.3, d - e * 0.3, q, q, EDGE],
    [0, d - e, 1, 0, EDGE],
    [0, -d + e, 1, 0, EDGE],
    [e * 0.3, -d + e * 0.3, q, -q, EDGE],
    [e, -d, 0.1, -0.99, EDGE],
    [e, -d, 0, -1, B],
    [1, -d, 0, -1, B],
  );
  const rows = [];
  for (const s of [1, -1])
    for (const [inn, up, na, nu, m] of around)
      rows.push(
        line.map((u) => {
          const w = wide(u),
            y = s * (inn === 1 ? 0 : Math.max(0, w - inn)),
            [x, z, t] = path(u),
            X = x - D / 2;
          // the slope of the rim along the diagonal, so the edge catches light the right way
          const slope = (wide(Math.min(D - end, u + 0.01)) - wide(Math.max(end, u - 0.01))) / 0.02,
            l = Math.hypot(1, Math.max(-6, Math.min(6, slope)));
          const nx = (-slope / l) * na,
            ny = (s * na) / l,
            px = X - Math.sin(t) * up,
            pz = z + Math.cos(t) * up;
          const n = [nx * Math.cos(t) - Math.sin(t) * nu, ny, nx * Math.sin(t) + Math.cos(t) * nu];
          // the diagonal points down and right
          return b.add(
            [(px + y) * q, (-px + y) * q, pz],
            [(n[0] + n[1]) * q, (-n[0] + n[1]) * q, n[2]],
            m,
            [(px + y) * q, (-px + y) * q],
          );
        }),
      );
  for (let j = 0; j < rows.length - 1; j++) {
    if (j === around.length - 1) continue;
    for (let i = 0; i < line.length - 1; i++) {
      const a = rows[j][i],
        c = rows[j][i + 1],
        f = rows[j + 1][i],
        g = rows[j + 1][i + 1];
      b.I.push(a, f, c, c, f, g);
    }
  }
  return b.done();
}
