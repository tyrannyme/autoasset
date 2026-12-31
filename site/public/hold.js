// Holding a thing: grab it, turn it any way, throw it, and let it land.
export const mul = (a, b) => [
  a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
  a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
  a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
];
export const unit = (v) => {
  const l = Math.hypot(...v) || 1;
  return v.map((x) => x / l);
};
export const about = ([x, y, z], angle) => {
  const s = Math.sin(angle / 2);
  return [x * s, y * s, z * s, Math.cos(angle / 2)];
};
export const turn = (q, v) => {
  const [x, y, z, w] = q,
    [a, b, c] = v;
  const i = w * a + y * c - z * b,
    j = w * b + z * a - x * c,
    k = w * c + x * b - y * a,
    l = -x * a - y * b - z * c;
  return [
    i * w - l * x - j * z + k * y,
    j * w - l * y - k * x + i * z,
    k * w - l * z - i * y + j * x,
  ];
};
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
// the turn that takes a to b, as an axis times an angle
const between = (a, b) => {
  let d = mul(b, [-a[0], -a[1], -a[2], a[3]]);
  if (d[3] < 0) d = d.map((x) => -x);
  const s = Math.hypot(d[0], d[1], d[2]);
  if (s < 1e-6) return [0, 0, 0];
  const k = (2 * Math.atan2(s, d[3])) / s;
  return [d[0] * k, d[1] * k, d[2] * k];
};
export const mix = (a, b, t) => {
  const v = between(a, b),
    l = Math.hypot(...v);
  return l < 1e-6
    ? b
    : mul(
        about(
          v.map((x) => x / l),
          l * t,
        ),
        a,
      );
};

// The camera looks down a little.
export const PITCH = (13 * Math.PI) / 180;
export const RIGHT = [1, 0, 0];
export const UP = [0, Math.cos(PITCH), -Math.sin(PITCH)];
export const EYE = [0, Math.sin(PITCH), Math.cos(PITCH)];

export const HALF = Math.tan((10 * Math.PI) / 180); // half the camera's angle
export const REACH = 1.62; // how far the picture reaches, in model sizes, from the middle
const S = Math.sin(PITCH),
  C = Math.cos(PITCH),
  FAR = REACH / HALF;
export const EYE_AT = [0, S * FAR, C * FAR];
export const calm = matchMedia("(prefers-reduced-motion: reduce)");
export const phone = matchMedia("(max-width:760px),(max-width:1023px) and (orientation:portrait)");

// Where a point on the square around the thing (−1 to 1) meets its box, in the thing's own space.
export function hitBox(x, y, q, at, half) {
  const d = [x * HALF, y * HALF * C - S, -y * HALF * S - C],
    back = [-q[0], -q[1], -q[2], q[3]];
  const o = turn(
      back,
      EYE_AT.map((v, i) => v - at[i]),
    ),
    r = turn(back, d);
  let a = -1e9,
    b = 1e9;
  for (let i = 0; i < 3; i++) {
    const p = (-half[i] - o[i]) / r[i],
      k = (half[i] - o[i]) / r[i];
    a = Math.max(a, Math.min(p, k));
    b = Math.min(b, Math.max(p, k));
  }
  return a < b;
}

// How far a side has come round, and which one it is.
export const facing = (q, face) => {
  const s = dot(turn(q, face), EYE),
    t = Math.min(1, Math.max(0, (s + 0.15) / 0.95));
  return { t: t * t * (3 - 2 * t), side: s > 0.3 ? "back" : "front" };
};

export function hold({
  el,
  front,
  back,
  face,
  hits,
  size,
  draw,
  onside,
  signal,
  hover = 0,
  awake = () => false,
}) {
  let q = front,
    w = [0, 0, 0],
    mode = "rest",
    goal = front,
    side = "front";
  let lift = 0,
    rise = 0,
    peel = null,
    touched = false,
    frame = 0,
    last = 0,
    drag = null;
  const on = (target, type, fn, more) => target.addEventListener(type, fn, { signal, ...more });

  function step(dt) {
    let up = 0;
    if (mode === "held" || mode === "peel") {
      const e = between(q, goal),
        k = mode === "held" ? 420 : 150,
        c = mode === "held" ? 36 : 24;
      w = w.map((x, i) => x + (e[i] * k - x * c) * dt);
      up = 1;
    } else if (mode === "free") {
      const slow = Math.exp(-1.35 * dt);
      w = w.map((x) => x * slow);
      up = 0.8;
      if (Math.hypot(...w) < 2) {
        // land on whichever side it is already heading for
        const speed = Math.hypot(...w),
          ahead =
            speed > 0.01
              ? mul(
                  about(
                    w.map((x) => x / speed),
                    speed * 0.5,
                  ),
                  q,
                )
              : q;
        const far = (r) => Math.hypot(...between(ahead, r));
        land(far(back) < far(front) ? back : front);
      }
    } else if (mode === "land") {
      let e = between(q, goal);
      const far = Math.hypot(...e),
        k = far > 0.95 ? 0.95 / far : 1;
      w = w.map((x, i) => x + (e[i] * k * 44 - x * 9.8) * dt);
      up = Math.min(0.8, far * 0.7);
      if (far < 0.002 && Math.hypot(...w) < 0.01) {
        q = goal;
        w = [0, 0, 0];
        mode = "rest";
      }
    } else {
      w = w.map((x) => x * Math.exp(-9 * dt));
    }
    const speed = Math.hypot(...w);
    if (speed > 1e-5)
      q = unit(
        mul(
          about(
            w.map((x) => x / speed),
            speed * dt,
          ),
          q,
        ),
      );
    if (side === "back" && mode !== "held") up = Math.max(up, hover);
    rise += ((up - lift) * 130 - rise * 14) * dt;
    lift += rise * dt;
  }

  function tick(now) {
    frame = 0;
    let dt = Math.min(0.05, (now - last) / 1000);
    last = now;
    for (; dt > 0; dt -= 0.004) step(Math.min(dt, 0.004));
    paint(now);
    const still = mode === "rest" && Math.hypot(...w) < 0.004 && Math.abs(rise) < 0.004;
    if (!still || awake()) wake(true);
  }
  function wake(more) {
    if (frame || signal.aborted) return;
    if (!more) last = performance.now();
    frame = requestAnimationFrame(tick);
  }
  function paint(now = performance.now()) {
    const { t, side: next } = facing(q, face);
    draw(q, lift, now);
    if (next !== side || !paint.done) {
      side = next;
      paint.done = true;
      onside?.(side);
    }
    el.dispatchEvent(new CustomEvent("turned", { detail: { t, side } }));
  }
  function land(where) {
    goal = where;
    mode = "land";
    if (calm.matches) {
      q = goal;
      w = [0, 0, 0];
      mode = "rest";
      lift = goal === back ? hover : 0;
      rise = 0;
    }
    wake();
  }
  const other = () => (side === "back" ? front : back);

  on(el, "pointerdown", (e) => {
    if (!e.isPrimary || e.button || e.target.closest("input,a,button") || !hits(e, q, lift)) return;
    touched = true;
    drag = {
      x: e.clientX,
      y: e.clientY,
      x0: e.clientX,
      y0: e.clientY,
      path: 0,
      trail: [],
      id: e.pointerId,
    };
  });
  // A finger on the thing turns it; a finger beside it scrolls the page.
  on(
    el,
    "touchstart",
    (e) => {
      const p = e.touches[0];
      if (e.touches.length === 1 && !e.target.closest("input,a,button") && hits(p, q, lift))
        e.preventDefault();
    },
    { passive: false },
  );
  on(el, "pointermove", (e) => {
    if (!drag) {
      el.style.cursor = hits(e, q, lift) ? "grab" : "";
      return;
    }
    if (e.pointerId !== drag.id) return;
    const dx = e.clientX - drag.x,
      dy = e.clientY - drag.y;
    if (mode !== "held") {
      if (Math.hypot(dx, dy) < 3) return;
      el.setPointerCapture(drag.id);
      el.style.cursor = "grabbing";
      document.activeElement?.blur?.();
      mode = "held";
      goal = q;
    }
    drag.x = e.clientX;
    drag.y = e.clientY;
    drag.path += Math.hypot(dx, dy);
    const r = size(); // the surface keeps up with the finger
    goal = unit(mul(mul(about(UP, dx / r), about(RIGHT, dy / r)), goal));
    drag.trail.push([e.timeStamp, dx / r, dy / r]);
    wake();
  });
  const drop = (e) => {
    if (!drag || e.pointerId !== drag.id) return;
    const { trail } = drag;
    drag = null;
    el.style.cursor = "";
    if (mode !== "held") return;
    const recent = trail.filter((p) => e.timeStamp - p[0] < 90);
    const time = Math.max(0.03, (e.timeStamp - (recent[0]?.[0] ?? e.timeStamp)) / 1000);
    const vx = recent.reduce((a, p) => a + p[1], 0) / time,
      vy = recent.reduce((a, p) => a + p[2], 0) / time;
    const speed = Math.hypot(vx, vy);
    if (speed > 0.9 && !calm.matches) {
      const k = Math.min(1, 15 / speed);
      w = UP.map((u, i) => (u * vx + RIGHT[i] * vy) * k);
      mode = "free";
    } else {
      // put down gently: it stays where it was put, or clicks into place when it is nearly there
      const near = [front, back].find((r) => Math.hypot(...between(q, r)) < 0.3);
      if (near) land(near);
      else mode = "rest";
    }
    wake();
  };
  on(el, "pointerup", drop);
  on(el, "pointercancel", drop);
  // the picture inside gives up its own hold on a finger when this takes over: that isn't a drop
  on(el, "lostpointercapture", (e) => {
    if (e.target === el) drop(e);
  });
  on(el, "dblclick", (e) => {
    if (!e.target.closest("input") && hits(e, q, lift)) api.flip();
  });
  on(el, "keydown", (e) => {
    if (e.target !== el) return;
    const push = {
      ArrowLeft: [UP, -1],
      ArrowRight: [UP, 1],
      ArrowUp: [RIGHT, -1],
      ArrowDown: [RIGHT, 1],
    }[e.key];
    if (push) {
      e.preventDefault();
      touched = true;
      const by = push[1] * (calm.matches ? 0.26 : 1);
      if (calm.matches) {
        q = unit(mul(about(push[0], by), q));
        mode = "rest";
      } else {
        w = w.map((x, i) => x * 0.7 + push[0][i] * by * 2.1);
        mode = "rest";
      }
      wake();
    } else if (e.key === "Enter" || e.key === " ") {
      e.preventDefault();
      api.flip();
    } else if (e.key === "Escape" || e.key === "Home") {
      e.preventDefault();
      land(front);
    }
  });

  const api = {
    flip() {
      touched = true;
      land(other());
    },
    // pull the corner of the page: from 0, this side, to 1, the other side
    peel(t) {
      if (!peel) peel = { from: side === "back" ? back : front, to: other() };
      touched = true;
      mode = "peel";
      goal = mix(peel.from, peel.to, t);
      wake();
    },
    letgo(t) {
      if (peel) land(t > 0.4 ? peel.to : peel.from);
      peel = null;
    },
    // a small lift of the edge, once, so it's clear that it moves
    nudge() {
      if (touched || calm.matches || mode !== "rest") return;
      const d = between(q, back),
        l = Math.hypot(...d);
      w = d.map((x) => (x / l) * 2.3);
      mode = "land";
      goal = front;
      wake();
    },
    get side() {
      return side;
    },
    get q() {
      return q;
    },
    get still() {
      return mode === "rest" && Math.hypot(...w) < 0.004;
    },
    paint,
    wake,
  };
  signal.addEventListener("abort", () => cancelAnimationFrame(frame));
  return api;
}
