// The live room: the thing on its floor, the name standing in front, and the plate that turns it.
import { hold, about, mul, hitBox, phone, RIGHT } from "./hold.js";
import { stage, picture } from "./stage.js";
import { read, plate, bent, LABEL } from "./shapes.js";
import { look, lower as below, FLOOR, LIGHT, PLATE } from "./thing.js";
import { shipping } from "./label.js";

const $ = (s, e = document) => e.querySelector(s);
const Y = [0, 1, 0];
export const REST = 0.46; // how far the plate is folded before you touch it
const solid = async (file, shade) => {
  const [mesh, ao] = await Promise.all([read(file), picture(shade)]);
  return { mesh, ao, rolls: true, kind: 1 };
};

// Everything that stands on the upper deck
export async function upper() {
  const label = {
    mesh: plate({
      w: 0.5,
      h: 0.403,
      d: 0.012,
      r: 0.026,
      e: 0.007,
      front: LABEL,
      at: [0, 0, -0.664],
      flip: true,
    }),
    kind: 3,
    label: shipping(),
  };
  return { thing: await solid("/art/v2/crate.bin", "/art/v2/crate-ao.webp"), label };
}
// And on the lower one
export async function made() {
  const [thing, others] = await Promise.all([
    solid("/art/v2/crate.bin", "/art/v2/crate-ao.webp"),
    solid("/art/v2/crates.bin", "/art/v2/crates-ao.webp"),
  ]);
  return { thing, others };
}

export function set(s, q, lift = 0) {
  const { thing, label, others } = s.things;
  thing.q = q;
  thing.at = [0, s.floor - s.low(thing) + 0.004 + Math.max(0, lift) * 0.1, 0];
  if (label) {
    label.q = q;
    label.at = thing.at;
  }
  if (others) {
    const { c, s: k } = others.mesh;
    others.size = k * 0.74;
    others.at = [1.42 + c[0] * 0.74, s.floor + c[1] * 0.74, -0.95 + c[2] * 0.74];
  }
}
export function build(canvas, parts, still) {
  const s = stage(canvas, { tint: LIGHT.tint, floor: FLOOR, still });
  if (!s) return null;
  for (const [name, part] of Object.entries(parts)) s.add(name, part);
  s.tint = LIGHT.strength;
  return s;
}

// Keep a picture going while something moves; when all is still, let the shadows settle and stop.
function painter(s, signal, tired) {
  let frame = 0,
    last = 0,
    quiet = 0,
    seen = 0;
  const settle = () => {
    frame = 0;
    if (signal.aborted) return;
    if (++quiet > 2) {
      last = 0;
      s.draw(1);
      if (s.settled) return;
    }
    frame = requestAnimationFrame(settle);
  };
  signal.addEventListener("abort", () => {
    cancelAnimationFrame(frame);
    s.end();
  });
  return {
    draw(more = 0) {
      if (signal.aborted) return;
      const now = performance.now();
      if (last && !document.hidden && ++seen > 4 && s.pace(now - last)) s.refit();
      if (s.tired) {
        tired();
        return;
      }
      last = now;
      quiet = 0;
      s.draw(more);
      if (!frame) frame = requestAnimationFrame(settle);
    },
  };
}

// Gives back nothing when this machine is too slow for it, and calls `tired` if it becomes too slow later.
export async function hero(el, { signal, onside, tired }) {
  await document.fonts.load('700 40px "Instrument Sans"');
  const root = $(".hero"),
    canvas = $(".room", root),
    h1 = $("h1");
  const [parts, name] = await Promise.all([upper(), read("/art/v2/name.bin")]);
  if (signal.aborted) return null;
  const s = build(canvas, {
    ...parts,
    name: { mesh: name, kind: 2 },
    plate: { mesh: bent(REST, { color: PLATE }), kind: 3, moves: true },
  });
  if (!s) return null;
  canvas.addEventListener(
    "webglcontextlost",
    () => {
      if (!signal.aborted) tired();
    },
    { signal },
  );
  const { thing, plate: tab } = s.things,
    pose = look();
  s.refit = () => {
    const R = root.getBoundingClientRect(),
      r = el.getBoundingClientRect(),
      b = $(".corner").getBoundingClientRect(),
      base = $("i", h1).getBoundingClientRect(),
      h = h1.getBoundingClientRect(),
      em = parseFloat(getComputedStyle(h1).fontSize);
    s.fit(R.width, R.height, r.left - R.left + r.width / 2, r.top - R.top + r.height / 2, r.width);
    // the name stands on the floor, exactly where the page's own heading is
    const g = s.ground(h.left - R.left, base.bottom - R.top),
      k = em / g.unit,
      n = s.things.name;
    n.size = name.s * k;
    n.at = [g.at[0] + name.c[0] * k, s.floor + (name.c[1] + 0.011) * k, g.at[2] + name.c[2] * k];
    // the plate stands beside it, leaning back a little
    const side = b.width - 16,
      p = s.ground(b.right - R.left - 8 - side / 2, b.bottom - R.top);
    tab.size = side / 2 / p.unit;
    tab.q = mul(about(Y, -0.2), about(RIGHT, -0.3));
    tab.at = [p.at[0], s.floor + tab.size * 0.965, p.at[2] - tab.size * 0.2];
    s.edge = s.ground(0, R.height - (phone.matches ? 10 : 14)).at[2];
  };
  s.refit();
  set(s, pose.front);
  // a first look at how fast this machine is; the very first picture only warms it up
  await s.time();
  let ms = await s.time();
  if (ms > 22) {
    s.ease(ms > 45 ? 0.3 : 0.55);
    s.refit();
    await s.time();
    ms = await s.time();
  }
  if (ms > 62 || signal.aborted) {
    s.end();
    return null;
  }
  const paint = painter(s, signal, tired);
  let was = "";
  const h = hold({
    el,
    signal,
    onside,
    ...pose,
    size: () => (el.clientWidth / 3.24) * 0.8,
    hits(e, q) {
      const r = el.getBoundingClientRect(),
        pad = e.pointerType === "touch" || e.identifier !== undefined ? 1.1 : 1;
      return hitBox(
        ((e.clientX - r.left) / r.width) * 2 - 1,
        1 - ((e.clientY - r.top) / r.height) * 2,
        q,
        thing.at,
        pose.half.map((x) => x * pad),
      );
    },
    draw(q, lift) {
      set(s, q, lift);
      const is = q.map((x) => x.toFixed(4)) + lift.toFixed(3) + tab.fold,
        same = is === was;
      was = is;
      paint.draw(0);
    },
  });
  el.addEventListener(
    "turned",
    (e) => {
      s.light = e.detail.t;
    },
    { signal },
  );
  h.fold = (v) => {
    if (Math.abs(v - (tab.fold ?? 0)) < 0.002) return;
    tab.fold = v;
    s.remake("plate", bent(v, { color: PLATE }));
  };
  h.room = s; // stills.cjs draws the plate with it
  const size = new ResizeObserver(() => {
    s.refit();
    h.paint();
  });
  size.observe(el);
  size.observe(root);
  signal.addEventListener("abort", () => size.disconnect());
  s.refit();
  h.paint();
  return h;
}

// The deck below: what the agent made stands on it, and can be picked up too.
export async function lower(signal) {
  const root = $(".below"),
    canvas = $(".room", root),
    el = $("figure", root);
  const parts = await made();
  if (signal.aborted) return;
  const s = build(canvas, parts);
  if (!s) return;
  const { thing } = s.things,
    stop = () => root.classList.remove("lit"),
    paint = painter(s, signal, stop);
  canvas.addEventListener("webglcontextlost", stop, { signal });
  let side = 1;
  s.refit = () => {
    const R = root.getBoundingClientRect(),
      r = $(".still", el).getBoundingClientRect(),
      f = el.getBoundingClientRect();
    side = r.width;
    s.fit(R.width, R.height, r.left - R.left + side / 2, r.top - R.top + side / 2, side);
    s.quiet = [
      1 - (f.bottom - R.top + 150) / R.height,
      1 - (f.bottom - R.top - 30) / R.height,
      0.8,
      0,
    ];
  };
  const h = hold({
    el,
    signal,
    ...below,
    back: below.front,
    size: () => (side / 3.24) * 0.9,
    hits(e, q) {
      const r = root.getBoundingClientRect(),
        [x, y] = s.middle();
      return hitBox(
        ((e.clientX - r.left - x) / side) * 2,
        (-(e.clientY - r.top - y) / side) * 2,
        q,
        thing.at,
        below.half,
      );
    },
    draw(q, lift) {
      set(s, q, lift);
      paint.draw(0);
    },
  });
  const size = new ResizeObserver(() => {
    s.refit();
    h.paint();
  });
  size.observe(root);
  signal.addEventListener("abort", () => size.disconnect());
  s.refit();
  h.paint();
  root.classList.add("lit");
}
